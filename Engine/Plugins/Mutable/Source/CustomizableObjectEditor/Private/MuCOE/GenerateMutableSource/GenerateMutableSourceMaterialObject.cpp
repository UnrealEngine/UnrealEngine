// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceMaterialObject.h"

#include "GenerateMutableSource.h"
#include "GenerateMutableSourceMacro.h"
#include "Materials/MaterialInterface.h"
#include "MuCO/LoadUtils.h"
#include "MuCOE/CustomizableObjectCompiler.h"
#include "MuCOE/Nodes/CONodeMaterialConstant.h"
#include "MuCOE/Nodes/CustomizableObjectNodeMacroInstance.h"
#include "MuCOE/Nodes/CustomizableObjectNodeMaterialParameter.h"
#include "MuCOE/Nodes/CustomizableObjectNodeTunnel.h"
#include "MuR/MutableTrace.h"
#include "MuT/NodeMaterialObjectReference.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


namespace UE::Mutable::Private
{
	Ptr<NodeMaterialObjectParameter> GenerateMutableSourceMaterialObjectParameter(const UCustomizableObjectNodeMaterialParameter& Node, FMutableGraphGenerationContext& GenerationContext)
	{
		const FString ParameterName = Node.GetParameterName(&GenerationContext.MacroNodesStack);

		const FGeneratedParameterKey Key = { Node.NodeGuid, ParameterName };
		if (const Ptr<NodeMaterialObjectParameter>* Generated = GenerationContext.GeneratedMaterialParameters.Find(Key))
		{
			return *Generated;
		}

		Ptr<NodeMaterialObjectParameter> Result = new NodeMaterialObjectParameter();
		Result->Name = ParameterName;
		Result->UID = GenerationContext.GetNodeIdUnique(&Node).ToString();
		Result->SetMessageContext(&Node);

		GenerationContext.MaterialParameterDefaultValues.Add(ParameterName, LoadObject(Node.DefaultValue));
		GenerationContext.ParameterUIDataMap.Add(ParameterName, FMutableParameterData(
			Node.ParamUIMetadata,
			EMutableParameterType::Material));

		GenerationContext.GeneratedMaterialParameters.Add(Key, Result);

		return Result;
	}


	Ptr<NodeMaterialObject> GenerateMutableSourceMaterialObjectReference(const UCONodeMaterialConstant& Node, FMutableGraphGenerationContext& GenerationContext)
	{
		Ptr<NodeMaterialObjectReference> Result = new NodeMaterialObjectReference();

		if (UMaterialInterface* Material = GenerationContext.LoadObject(Node.Material))
		{
			constexpr bool bDuplicate = false;
			Result->ObjectId = GenerationContext.CompilationContext->PassthroughObjectFactory.Add(*Material, bDuplicate);
		}

		return Result;
	}


	Ptr<NodeMaterialObject> GenerateMutableSourceMaterialObject(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
	{
		MUTABLE_CPUPROFILER_SCOPE(GenerateMutableSourceMaterialObject);

		check(Pin)
		RETURN_ON_CYCLE(*Pin, GenerationContext)

		CheckNode(*Pin, GenerationContext);

		UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

		const FGeneratedKey Key(reinterpret_cast<void*>(&GenerateMutableSourceMaterialObject), *Pin, *Node, GenerationContext);
		if (const FGeneratedData* Generated = GenerationContext.Generated.Find(Key))
		{
			return static_cast<NodeMaterialObject*>(Generated->Node.get());
		}

		bool bCacheNode = true;
		Ptr<NodeMaterialObject> Result;

		if (const UCustomizableObjectNodeMaterialParameter* MaterialParameterNode = Cast<UCustomizableObjectNodeMaterialParameter>(Node))
		{
			Result = GenerateMutableSourceMaterialObjectParameter(*MaterialParameterNode, GenerationContext);
		}
		else if (const UCONodeMaterialConstant* MaterialConstantNode = Cast<UCONodeMaterialConstant>(Node))
		{
			Result = GenerateMutableSourceMaterialObjectReference(*MaterialConstantNode, GenerationContext);
		}
		else if (Cast<UCustomizableObjectNodeMacroInstance>(Node) || Cast<UCustomizableObjectNodeTunnel>(Node))
		{
			bCacheNode = false;

			Result = GenerateMutableSourceMacro<NodeMaterialObject>(*Pin, GenerationContext, GenerateMutableSourceMaterialObject);
		}
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
		}

		if (Result)
		{
			Result->SetMessageContext(Node);
		}

		if (bCacheNode)
		{
			GenerationContext.Generated.Add(Key, FGeneratedData(Node, Result));
			GenerationContext.GeneratedNodes.Add(Node);
		}

		return Result;
	}
}


#undef LOCTEXT_NAMESPACE
