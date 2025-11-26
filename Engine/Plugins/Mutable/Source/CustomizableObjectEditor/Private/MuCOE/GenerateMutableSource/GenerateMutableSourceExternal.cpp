// Copyright Epic Games, Inc. All Rights Reserved.


#include "GenerateMutableSourceExternal.h"

#include "GenerateMutableSourceColor.h"
#include "GenerateMutableSourceFloat.h"
#include "GenerateMutableSourceImage.h"
#include "GenerateMutableSourceMacro.h"
#include "GenerateMutableSourceMaterial.h"
#include "GenerateMutableSourceMesh.h"
#include "MuCO/ICustomizableObjectModulePrivate.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CONodeExternalOperation.h"
#include "MuCOE/Nodes/CONodeExternalTypeParameter.h"
#include "MuCOE/Nodes/ExternalTypeCustomization.h"
#include "MuR/External/FloatAdapter.h"
#include "MuR/External/MaterialAdapter.h"
#include "MuR/External/MeshAdapter.h"
#include "MuR/External/Operation.h"
#include "MuR/External/TextureAdapter.h"
#include "MuR/External/VectorAdapter.h"
#include "MuT/NodeExternalOperation.h"
#include "MuT/NodeExternalParameter.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeExternal> GenerateMutableSourceExternal(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext, const FSourceExternalOptions& Options)
{
	check(Pin)
	RETURN_ON_CYCLE(*Pin, GenerationContext)

	CheckNumOutputs(*Pin, GenerationContext);
	
	UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

	FGeneratedSourceExternalKey Key;
	Key.Pin = Pin;
	Key.Options = Options;
	
	if (const FGeneratedSourceExternalData* Generated = GenerationContext.GeneratedSourceExternals.Find(Key))
	{
		return Generated->Node;
	}

	if (Node->IsNodeOutDatedAndNeedsRefresh())
	{
		Node->SetRefreshNodeWarning();
	}
	
	UCustomizableObjectNode* EditorNode = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeExternal> Result;
	bool bCacheNode = true;
	
	if (const UCONodeExternalOperation* TypedNodeExternal = Cast<UCONodeExternalOperation>(EditorNode))
	{
		[&]()
		{
			const UE::Mutable::FExternalOperation* Operation = TypedNodeExternal->OperationInstancedStruct.GetPtr<UE::Mutable::FExternalOperation>();
			if (!Operation)
			{
				FText Msg = FText::Format(LOCTEXT("ExternalNotLoaded", "Node is using an external operation which has not been loaded: {0}"), FText::FromName(TypedNodeExternal->CachedOperationName));
				GenerationContext.Log(Msg, TypedNodeExternal, EMessageSeverity::Error);
				return;
			}

			const UScriptStruct* ExternalType;
			if (ContainsUObject(*Operation, ExternalType))
			{
				FText Msg = FText::Format(LOCTEXT("TypeUObject", "Operation contains UObject properties. Operation: {0} Type: {1}"), FText::FromName(TypedNodeExternal->CachedOperationName), FText::FromName(ExternalType->GetFName()));
				GenerationContext.Log(Msg, TypedNodeExternal, EMessageSeverity::Error);
				return;
			}
				
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeExternalOperation> ExternalNode = new UE::Mutable::Private::NodeExternalOperation();
            				
            ExternalNode->OperationInstancedStruct = TypedNodeExternal->OperationInstancedStruct;

            TArray<TPair<FName, const UScriptStruct*>> Inputs = Operation->GetInputs();
            for (const TPair<FName, const UScriptStruct*>& Pair : Inputs)
            {
            	const FName& InputName = Pair.Key;
            
            	const FEdGraphPinReference* InputResult = TypedNodeExternal->InputPins.FindByPredicate([&](const FEdGraphPinReference& Element)
            	{
            		return TypedNodeExternal->GetPinData<UCONodeExtenalPinData>(*Element.Get()).Name == InputName;
            	});
        
            	if (!InputResult)
            	{
            		FText Msg = FText::Format(LOCTEXT("ExternalInputNotFound", "Can not find input in external operation: {0}"), FText::FromName(InputName));
            		GenerationContext.Log(Msg, TypedNodeExternal, EMessageSeverity::Error);
            		continue;
            	}

            	const UEdGraphPin* ConnectedPin = FollowInputPin(*InputResult->Get());
            	if (!ConnectedPin)
            	{
            		FText Msg = FText::Format(LOCTEXT("ExternalInputNotConnected", "External operation input not connected: {0}"), FText::FromName(InputName));
            		GenerationContext.Log(Msg, TypedNodeExternal, EMessageSeverity::Error);
            		continue;
            	}

            	const UScriptStruct* InputType = Pair.Value;
            
            	if (InputType == UE::Mutable::FMeshAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMesh> SourceNode = GenerateMutableSourceMesh(ConnectedPin, GenerationContext, Options.MeshOptions, Options.bLinkedToExtendMaterial, Options.bOnlyConnectedLOD);
            		ExternalNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FTextureAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeImage> SourceNode = GenerateMutableSourceImage(ConnectedPin, GenerationContext, Options.ReferenceTextureSize);
            		ExternalNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FFloatAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeScalar> SourceNode = GenerateMutableSourceFloat(ConnectedPin, GenerationContext);
            		ExternalNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FVectorAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeColour> SourceNode = GenerateMutableSourceColor(ConnectedPin, GenerationContext);
            		ExternalNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FMaterialAdapter::StaticStruct())
            	{
					FGenerationMaterialOptions MaterialOptions;
					MaterialOptions.SurfaceNode = Options.SurfaceNode;

            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterial> SourceNode = GenerateMutableSourceMaterial(ConnectedPin, GenerationContext, MaterialOptions);
            		ExternalNode->Inputs.Add(SourceNode);
            	}
            	else
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::Node> SourceNode = GenerateMutableSourceExternal(ConnectedPin, GenerationContext, Options);
            		ExternalNode->Inputs.Add(SourceNode);
            	}	
            }

			Result = ExternalNode;
		}();		
	}

	if (const UCONodeExternalTypeParameter* TypeNodeExternalParameter = Cast<UCONodeExternalTypeParameter>(EditorNode))
	{
		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeExternalParameter> ExternalParameterNode = new UE::Mutable::Private::NodeExternalParameter();

		ExternalParameterNode->Name = TypeNodeExternalParameter->GetParameterName(&GenerationContext.MacroNodesStack);
		ExternalParameterNode->UID = GenerationContext.GetNodeIdUnique(Node).ToString();
		ExternalParameterNode->DefaultValue = UE::Mutable::Private::MakeManaged<FInstancedStruct>(TypeNodeExternalParameter->DefaultValue);

		GenerationContext.ExternalTypeParameterDefaultValues.Add(TypeNodeExternalParameter->GetParameterName(), TypeNodeExternalParameter->DefaultValue);
		GenerationContext.ExternalTypeParameterTypes.Add(TypeNodeExternalParameter->GetParameterName(), TypeNodeExternalParameter->DefaultValue.GetScriptStruct());
		
		Result = ExternalParameterNode;
	}
	
	else if (const UCustomizableObjectNodeMacroInstance* TypedNodeMacro = Cast<UCustomizableObjectNodeMacroInstance>(Node))
	{
		bCacheNode = false;

		Result = GenerateMutableSourceMacro<UE::Mutable::Private::NodeExternal>(*Pin, GenerationContext, GenerateMutableSourceExternal, Options);
	}

	else if (const UCustomizableObjectNodeTunnel* TypedNodeTunnel = Cast<UCustomizableObjectNodeTunnel>(Node))
	{
		bCacheNode = false;

		Result = GenerateMutableSourceMacro<UE::Mutable::Private::NodeExternal>(*Pin, GenerationContext, GenerateMutableSourceExternal, Options);
	}
	
	if (Result)
	{
		Result->SetMessageContext(Node);
	}

	if (bCacheNode)
	{
		FGeneratedSourceExternalData CacheData;
		CacheData.Node = Result;
	
		GenerationContext.GeneratedSourceExternals.Add(Key, CacheData);
		GenerationContext.GeneratedNodes.Add(Node);	
	}

	return Result;
}


#undef LOCTEXT_NAMESPACE
