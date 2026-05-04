// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceSkeletalMeshObject.h"

#include "GenerateMutableSource.h"
#include "GenerateMutableSourceSurface.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNodeSkeletalMeshParameter.h"
#include "MuR/MutableTrace.h"
#include "MuT/NodeSkeletalMeshObjectParameter.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


namespace UE::Mutable::Private
{
	Ptr<NodeSkeletalMeshObjectParameter> GenerateMutableSourceSkeletalMeshObjectParameter(const UCustomizableObjectNodeSkeletalMeshParameter& Node, FMutableGraphGenerationContext& GenerationContext)
	{
		Ptr<NodeSkeletalMeshObjectParameter> Result;

		const FGeneratedParameterKey Key = { Node.NodeGuid, Node.GetParameterName(&GenerationContext.MacroNodesStack) };
		if (const Ptr<NodeSkeletalMeshObjectParameter>* GeneratedSkeletalMeshParameter = GenerationContext.GeneratedSkeletalMeshParameters.Find(Key))
		{
			return GeneratedSkeletalMeshParameter->get();
		}
	
		if (const UCustomizableObjectNodeSkeletalMeshParameter* TypedNodeParam = Cast<UCustomizableObjectNodeSkeletalMeshParameter>(&Node))
		{
			Ptr<NodeSkeletalMeshObjectParameter> SkeletalMeshNode = new NodeSkeletalMeshObjectParameter();

			SkeletalMeshNode->Name = TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack);
			SkeletalMeshNode->UID = GenerationContext.GetNodeIdUnique(&Node).ToString();
		
			GenerationContext.SkeletalMeshParameterDefaultValues.Add(TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack), LoadObject(TypedNodeParam->DefaultValue));

			GenerationContext.ParameterUIDataMap.Add(TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack), FMutableParameterData(
				TypedNodeParam->ParamUIMetadata,
				EMutableParameterType::SkeletalMesh));

			Result = SkeletalMeshNode;
		}
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), &Node);
		}

		if (Result)
		{
			Result->SetMessageContext(&Node);
		}
	
		GenerationContext.GeneratedSkeletalMeshParameters.Add(Key, Result);
	
		return Result;
	}

	
	Ptr<NodeSkeletalMeshObject> GenerateMutableSourceSkeletalMeshObject(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
	{
		MUTABLE_CPUPROFILER_SCOPE(GenerateMutableSourceSkeletalMeshObject);

		check(Pin)
		RETURN_ON_CYCLE(*Pin, GenerationContext)

		CheckNode(*Pin, GenerationContext);

		UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());
		
		FGeneratedSourceSkeletalMeshObjectKey Key;
		Key.Pin = Pin;

		Ptr<NodeSkeletalMeshObject> Result;
		
		if (const FGeneratedSourceSkeletalMeshObjectData* Generated = GenerationContext.GeneratedSourceSkeletalMeshObject.Find(Key))
		{
			return Generated->Node;
		}

		if (UCustomizableObjectNodeSkeletalMeshParameter* CONodeSkeletalMeshParameter = Cast<UCustomizableObjectNodeSkeletalMeshParameter>(Node))
		{
			Result = GenerateMutableSourceSkeletalMeshObjectParameter(*CONodeSkeletalMeshParameter, GenerationContext);
		}
		
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
		}
		
		if (Result)
		{
			Result->SetMessageContext(Node);
		}

		FGeneratedSourceSkeletalMeshObjectData Data;
		Data.Node = Result;
		
		GenerationContext.GeneratedSourceSkeletalMeshObject.Add(Key, Data);
		GenerationContext.GeneratedNodes.Add(Node);

		return Result;
	}
}


#undef LOCTEXT_NAMESPACE
