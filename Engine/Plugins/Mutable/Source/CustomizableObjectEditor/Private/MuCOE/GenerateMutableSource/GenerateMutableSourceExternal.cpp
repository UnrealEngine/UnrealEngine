// Copyright Epic Games, Inc. All Rights Reserved.


#include "GenerateMutableSourceExternal.h"

#include "GenerateMutableSourceColor.h"
#include "GenerateMutableSourceFloat.h"
#include "GenerateMutableSourceImage.h"
#include "GenerateMutableSourceMacro.h"
#include "GenerateMutableSourceMesh.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CONodeExternal.h"
#include "MuR/External/FloatAdapter.h"
#include "MuR/External/MaterialAdapter.h"
#include "MuR/External/MeshAdapter.h"
#include "MuR/External/Operation.h"
#include "MuR/External/TextureAdapter.h"
#include "MuR/External/VectorAdapter.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeExternal> GenerateMutableSourceExtension(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext, const FSourceExtensionOptions& Options)
{
	check(Pin)
	RETURN_ON_CYCLE(*Pin, GenerationContext)

	CheckNumOutputs(*Pin, GenerationContext);
	
	UCustomizableObjectNode* InNode = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

	FGeneratedSourceExtensionKey Key;
	Key.Pin = Pin;
	Key.Options = Options;
	
	if (const FGeneratedSourceExtensionData* Generated = GenerationContext.GeneratedSourceExtensions.Find(Key))
	{
		return Generated->Node;
	}

	if (InNode->IsNodeOutDatedAndNeedsRefresh())
	{
		InNode->SetRefreshNodeWarning();
	}
	
	UCustomizableObjectNode* EditorNode = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeExternal> Result;
	bool bCacheNode = true;
	
	if (const UCONodeExternal* TypedNodeExtension = Cast<UCONodeExternal>(EditorNode))
	{
		[&]()
		{
			const UE::Mutable::FExternalOperation* Operation = TypedNodeExtension->OperationInstancedStruct.GetPtr<UE::Mutable::FExternalOperation>();
			if (!Operation)
			{
				FText Msg = FText::Format(LOCTEXT("ExtensionNotLoaded", "Node is using an external operation which has not been loaded: {0}"), FText::FromName(TypedNodeExtension->CachedOperationName));
				GenerationContext.Log(Msg, TypedNodeExtension, EMessageSeverity::Error);
				return;
			}
			
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeExternal> ExtensionNode = new UE::Mutable::Private::NodeExternal();
            				
            ExtensionNode->OperationInstancedStruct = TypedNodeExtension->OperationInstancedStruct;

            TArray<TPair<FName, const UScriptStruct*>> Inputs = Operation->GetInputs();
            for (const TPair<FName, const UScriptStruct*>& Pair : Inputs)
            {
            	const FName& InputName = Pair.Key;
            
            	const FEdGraphPinReference* InputResult = TypedNodeExtension->InputPins.FindByPredicate([&](const FEdGraphPinReference& Element)
            	{
            		return TypedNodeExtension->GetPinData<UCONodeExtensionPinData>(*Element.Get()).Name == InputName;
            	});
        
            	if (!InputResult)
            	{
            		FText Msg = FText::Format(LOCTEXT("ExtensionInputNotFound", "Can not find input in external operation: {0}"), FText::FromName(InputName));
            		GenerationContext.Log(Msg, TypedNodeExtension, EMessageSeverity::Error);
            		continue;
            	}

            	const UEdGraphPin* ConnectedPin = FollowInputPin(*InputResult->Get());
            	if (!ConnectedPin)
            	{
            		FText Msg = FText::Format(LOCTEXT("ExtensionInputNotConnected", "External operation input not connected: {0}"), FText::FromName(InputName));
            		GenerationContext.Log(Msg, TypedNodeExtension, EMessageSeverity::Error);
            		continue;
            	}

            	const UScriptStruct* InputType = Pair.Value;
            
            	if (InputType == UE::Mutable::FMeshAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMesh> SourceNode = GenerateMutableSourceMesh(ConnectedPin, GenerationContext, Options.MeshOptions, Options.bLinkedToExtendMaterial, Options.bOnlyConnectedLOD);
            		ExtensionNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FTextureAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeImage> SourceNode = GenerateMutableSourceImage(ConnectedPin, GenerationContext, Options.ReferenceTextureSize);
            		ExtensionNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FFloatAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeScalar> SourceNode = GenerateMutableSourceFloat(ConnectedPin, GenerationContext);
            		ExtensionNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FVectorAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeColour> SourceNode = GenerateMutableSourceColor(ConnectedPin, GenerationContext);
            		ExtensionNode->Inputs.Add(SourceNode);
            	}
            	else if (InputType == UE::Mutable::FMaterialAdapter::StaticStruct())
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeColour> SourceNode = GenerateMutableSourceColor(ConnectedPin, GenerationContext);
            		ExtensionNode->Inputs.Add(SourceNode);
            	}
            	else
            	{
            		UE::Mutable::Private::Ptr<UE::Mutable::Private::Node> SourceNode = GenerateMutableSourceExtension(ConnectedPin, GenerationContext, Options);
            		ExtensionNode->Inputs.Add(SourceNode);
            	}	
            }

			Result = ExtensionNode;
		}();		
	}

	else if (const UCustomizableObjectNodeMacroInstance* TypedNodeMacro = Cast<UCustomizableObjectNodeMacroInstance>(InNode))
	{
		bCacheNode = false;

		Result = GenerateMutableSourceMacro<UE::Mutable::Private::NodeExternal>(*Pin, GenerationContext, GenerateMutableSourceExtension, Options);
	}

	else if (const UCustomizableObjectNodeTunnel* TypedNodeTunnel = Cast<UCustomizableObjectNodeTunnel>(InNode))
	{
		bCacheNode = false;

		Result = GenerateMutableSourceMacro<UE::Mutable::Private::NodeExternal>(*Pin, GenerationContext, GenerateMutableSourceExtension, Options);
	}
	
	if (Result)
	{
		Result->SetMessageContext(InNode);
	}

	if (bCacheNode)
	{
		FGeneratedSourceExtensionData CacheData;
		CacheData.Node = Result;
	
		GenerationContext.GeneratedSourceExtensions.Add(Key, CacheData);
		GenerationContext.GeneratedNodes.Add(InNode);	
	}

	return Result;
}


#undef LOCTEXT_NAMESPACE