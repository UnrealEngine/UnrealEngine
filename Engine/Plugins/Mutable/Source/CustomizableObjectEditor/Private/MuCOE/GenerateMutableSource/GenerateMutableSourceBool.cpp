// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceBool.h"

#include "GenerateMutableSource.h"
#include "EdGraph/EdGraphPin.h"
#include "MuCOE/Nodes/CONodeBoolConstant.h"
#include "MuCOE/Nodes/CONodeBoolParameter.h"
#include "MuR/Ptr.h"
#include "MuT/NodeBool.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBool> GenerateMutableSourceBoolConstant(const UCONodeBoolConstant& Node, const FMutableGraphGenerationContext& GenerationContext)
{
	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBoolConstant> Constant = new UE::Mutable::Private::NodeBoolConstant();
	Constant->Value = Node.Value;
	
	return Constant;
}


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBool> GenerateMutableSourceBoolParameter(const UCONodeBoolParameter& Node, FMutableGraphGenerationContext& GenerationContext)
{
	const FGeneratedParameterKey Key = { Node.NodeGuid, Node.GetParameterName(&GenerationContext.MacroNodesStack) };
	if (const UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBoolParameter>* GeneratedBoolParameter = GenerationContext.GeneratedBoolParameters.Find(Key))
	{
		return GeneratedBoolParameter->get();
	}

	const FString ParameterName = Node.GetParameterName(&GenerationContext.MacroNodesStack);

	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBoolParameter> Parameter = new UE::Mutable::Private::NodeBoolParameter();
	Parameter->DefaultValue = Node.DefaultValue;
	Parameter->Name = ParameterName;
	Parameter->UID = GenerationContext.GetNodeIdUnique(&Node).ToString();
	Parameter->Ranges.SetNum(0);
	
	GenerationContext.ParameterUIDataMap.Add(ParameterName, FMutableParameterData(
		Node.ParamUIMetadata,
		EMutableParameterType::Bool));
	
	GenerationContext.GeneratedBoolParameters.Add(Key, Parameter);
	
	return Parameter;
}


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBool> GenerateMutableSourceBool(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)	
{
	MUTABLE_CPUPROFILER_SCOPE(GenerateMutableSourceBool);

	check(Pin)
	RETURN_ON_CYCLE(*Pin, GenerationContext)

	CheckNode(*Pin, GenerationContext);
	
	UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());
	const FGeneratedKey Key(reinterpret_cast<void*>(&GenerateMutableSourceBool), *Pin, *Node, GenerationContext);
	if (const FGeneratedData* Generated = GenerationContext.Generated.Find(Key))
	{
		return static_cast<UE::Mutable::Private::NodeBool*>(Generated->Node.get());
	}

	if (Node->IsNodeOutDatedAndNeedsRefresh())
	{
		Node->SetRefreshNodeWarning();
	}

	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBool> Result;
	
	if (const UCONodeBoolParameter* BoolParameter = Cast<UCONodeBoolParameter>(Node))
	{
		Result = GenerateMutableSourceBoolParameter(*BoolParameter, GenerationContext);
	}
	else if (const UCONodeBoolConstant* BoolConstant = Cast<UCONodeBoolConstant>(Node))
	{
		Result = GenerateMutableSourceBoolConstant(*BoolConstant, GenerationContext);
	}
	else
	{
		GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
	}

	FGeneratedData CacheData = FGeneratedData(Node, Result);
	GenerationContext.Generated.Add(Key, CacheData);
	GenerationContext.GeneratedNodes.Add(Node);

	if (Result)
	{
		Result->SetMessageContext(Node);
	}

	return Result;
}


#undef LOCTEXT_NAMESPACE

