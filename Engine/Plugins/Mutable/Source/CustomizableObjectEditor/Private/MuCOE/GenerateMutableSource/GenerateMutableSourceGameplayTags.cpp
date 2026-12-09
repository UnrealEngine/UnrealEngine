// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuCOE/GenerateMutableSource/GenerateMutableSourceGameplayTags.h"

#include "MuCO/MutableGameplayTagsTypeUtils.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSource.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceBool.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceFloat.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceMacro.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CONodeConditional.h"
#include "MuCOE/Nodes/CONodeGameplayTagsAppend.h"
#include "MuCOE/Nodes/CONodeGameplayTagsConstant.h"
#include "MuCOE/Nodes/CONodeGameplayTagsParameter.h"
#include "MuCOE/Nodes/CONodeSwitch.h"
#include "MuT/NodeGameplayTagsAppend.h"
#include "MuT/NodeGameplayTagsConditional.h"
#include "MuT/NodeGameplayTagsConstant.h"
#include "MuT/NodeGameplayTagsParameter.h"
#include "MuT/NodeGameplayTagsSwitch.h"
#include "MuT/NodeScalarEnumParameter.h"


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTagsSwitch> GenerateMutableSourceGameplayTagsSwitch(UCONodeSwitch& Node, FMutableGraphGenerationContext& GenerationContext)
{
	using namespace UE::Mutable::Private;

	Ptr<NodeGameplayTagsSwitch> Result = new NodeGameplayTagsSwitch();

	const UEdGraphPin* SwitchParameter = Node.SwitchParameterPinReference.Get();
	check(SwitchParameter);
	if (FollowInputPinArray(*SwitchParameter).Num() > 1)
	{
		GenerationContext.Log(LOCTEXT("InvalidEnumInSwitchGameplayTags", "Switch nodes must have a single enum with all the options inside. Please remove all the enums but one and refresh the switch node."), &Node);
		return Result;
	}

	if (const UEdGraphPin* EnumPin = FollowInputPin(*SwitchParameter))
	{
		const Ptr<NodeScalar> SwitchParam = GenerateMutableSourceFloat(EnumPin, GenerationContext);

		if (!SwitchParam)
		{
			const FText Message = LOCTEXT("FailedToGenerateSwitchParamGameplayTags", "Could not generate switch enum parameter. Please refresh the switch node and connect an enum.");
			GenerationContext.Log(Message, &Node);

			return Result;
		}

		if (SwitchParam->GetType() != NodeScalarEnumParameter::GetStaticType())
		{
			const FText Message = LOCTEXT("WrongSwitchParamTypeGameplayTags", "Switch parameter of incorrect type.");
			GenerationContext.Log(Message, &Node);

			return Result;
		}

		{
			const NodeScalarEnumParameter* EnumParameter = static_cast<const NodeScalarEnumParameter*>(SwitchParam.get());
			if (!DoOptionsMatchEnum(Node, *EnumParameter))
			{
				const FText Message = LOCTEXT("MismatchedSwitchGameplayTags", "Switch enum and switch node have different options. Please refresh the switch node to make sure the outcomes are labeled properly.");
				GenerationContext.Log(Message, &Node);
				Node.SetRefreshNodeWarning();
			}
		}

		const int32 NumSwitchOptions = Node.SwitchPins.Num();

		Result->Parameter = SwitchParam;
		Result->Options.SetNum(NumSwitchOptions);

		for (int32 SelectorIndex = 0; SelectorIndex < NumSwitchOptions; ++SelectorIndex)
		{
			const UEdGraphPin* SwitchPin = Node.SwitchPins[SelectorIndex].Get();
			check(SwitchPin);
			if (const UEdGraphPin* ConnectedPin = FollowInputPin(*SwitchPin))
			{
				Result->Options[SelectorIndex] = GenerateMutableSourceGameplayTags(ConnectedPin, GenerationContext);
			}
		}

		return Result;
	}
	else
	{
		GenerationContext.Log(LOCTEXT("NoEnumParamInSwitchGameplayTags", "Switch nodes must have an enum switch parameter. Please connect an enum and refresh the switch node."), &Node);
		return Result;
	}
}


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTagsConditional> GenerateMutableSourceGameplayTagsConditional(const UCONodeConditional& Node, FMutableGraphGenerationContext& GenerationContext)
{
	using namespace UE::Mutable::Private;

	Ptr<NodeGameplayTagsConditional> Result = new NodeGameplayTagsConditional();

	// Condition
	{
		const UEdGraphPin* ConditionInputPin = Node.ConditionPinReference.Get();
		check(ConditionInputPin);
		if (const UEdGraphPin* ConnectedPin = FollowInputPin(*ConditionInputPin))
		{
			Result->Condition = GenerateMutableSourceBool(ConnectedPin, GenerationContext);
		}
		else
		{
			const FText Message = LOCTEXT("GameplayTagsConditional_MissingCondition", "Unable to generate Gameplay Tags conditional node. Required Conditional connection not found.");
			GenerationContext.Log(Message, &Node, EMessageSeverity::Error);
		}
	}

	// True option
	{
		const UEdGraphPin* TrueOptionPin = Node.TrueOptionPinReference.Get();
		check(TrueOptionPin);
		if (const UEdGraphPin* ConnectedPin = FollowInputPin(*TrueOptionPin))
		{
			Result->True = GenerateMutableSourceGameplayTags(ConnectedPin, GenerationContext);
		}
	}

	// False option
	{
		const UEdGraphPin* FalseOptionPin = Node.FalseOptionPinReference.Get();
		check(FalseOptionPin);
		if (const UEdGraphPin* ConnectedPin = FollowInputPin(*FalseOptionPin))
		{
			Result->False = GenerateMutableSourceGameplayTags(ConnectedPin, GenerationContext);
		}
	}

	return Result;
}


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTagsParameter> GenerateMutableSourceGameplayTagsParameter(const UCONodeGameplayTagsParameter& Node, FMutableGraphGenerationContext& GenerationContext)
{
	using namespace UE::Mutable::Private;

	const FString ParameterName = Node.GetParameterName(&GenerationContext.MacroNodesStack);
	const FGeneratedParameterKey Key = { Node.NodeGuid, ParameterName };

	if (const Ptr<NodeGameplayTagsParameter>* GeneratedGameplayTagsParameter = GenerationContext.GeneratedGameplayTagsParameters.Find(Key))
	{
		return GeneratedGameplayTagsParameter->get();
	}

	Ptr<NodeGameplayTagsParameter> Result = new NodeGameplayTagsParameter();
	Result->Name = ParameterName;
	Result->UID = GenerationContext.GetNodeIdUnique(&Node).ToString();
	Result->DefaultValue = GameplayTagsUtils::MakeGameplayTagSet(Node.DefaultValue);

	GenerationContext.ParameterUIDataMap.Add(ParameterName, FMutableParameterData(
		Node.ParamUIMetadata));

	GenerationContext.GeneratedGameplayTagsParameters.Add(Key, Result);

	return Result;
}


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTagsAppend> GenerateMutableSourceGameplayTagsAppend(const UCONodeGameplayTagsAppend& Node, FMutableGraphGenerationContext& GenerationContext)
{
	using namespace UE::Mutable::Private;

	Ptr<NodeGameplayTagsAppend> Result = new NodeGameplayTagsAppend();

	for (const FEdGraphPinReference& InputPinReference : Node.InputPinReferences)
	{
		const UEdGraphPin* InputPin = InputPinReference.Get();
		check(InputPin);
		if (const UEdGraphPin* ConnectedPin = FollowInputPin(*InputPin))
		{
			if (Ptr<NodeGameplayTags> InputNode = GenerateMutableSourceGameplayTags(ConnectedPin, GenerationContext))
			{
				Result->Inputs.Add(InputNode);
			}
		}
	}

	return Result;
}


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTags> GenerateMutableSourceGameplayTags(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
{
	check(Pin);
	RETURN_ON_CYCLE(*Pin, GenerationContext)

	CheckNode(*Pin, GenerationContext);

	UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

	const FGeneratedKey Key(reinterpret_cast<void*>(&GenerateMutableSourceGameplayTags), *Pin, *Node, GenerationContext);
	if (const FGeneratedData* Generated = GenerationContext.Generated.Find(Key))
	{
		return static_cast<UE::Mutable::Private::NodeGameplayTags*>(Generated->Node.get());
	}

	if (Node->IsNodeOutDatedAndNeedsRefresh())
	{
		Node->SetRefreshNodeWarning();
	}

	bool bCacheNode = true;

	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTags> Result;

	if (const UCONodeGameplayTagsConstant* TypedNodeConstant = Cast<UCONodeGameplayTagsConstant>(Node))
	{
		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTagsConstant> ConstantNode = new UE::Mutable::Private::NodeGameplayTagsConstant();
		ConstantNode->Value = GameplayTagsUtils::MakeGameplayTagSet(TypedNodeConstant->Value);
		Result = ConstantNode;
	}

	else if (const UCONodeGameplayTagsParameter* TypedNodeParam = Cast<UCONodeGameplayTagsParameter>(Node))
	{
		Result = GenerateMutableSourceGameplayTagsParameter(*TypedNodeParam, GenerationContext);
	}

	else if (const UCONodeGameplayTagsAppend* TypedNodeAppend = Cast<UCONodeGameplayTagsAppend>(Node))
	{
		Result = GenerateMutableSourceGameplayTagsAppend(*TypedNodeAppend, GenerationContext);
	}

	else if (UCONodeSwitch* GameplayTagsSwitchNode = CastSwitch(Node, UEdGraphSchema_CustomizableObject::PC_GameplayTags))
	{
		Result = GenerateMutableSourceGameplayTagsSwitch(*GameplayTagsSwitchNode, GenerationContext);
	}

	else if (const UCONodeConditional* GameplayTagsConditionalNode = CastConditional(Node, UEdGraphSchema_CustomizableObject::PC_GameplayTags))
	{
		Result = GenerateMutableSourceGameplayTagsConditional(*GameplayTagsConditionalNode, GenerationContext);
	}

	else if (Cast<UCustomizableObjectNodeMacroInstance>(Node) || Cast<UCustomizableObjectNodeTunnel>(Node))
	{
		bCacheNode = false;

		Result = GenerateMutableSourceMacro<UE::Mutable::Private::NodeGameplayTags>(*Pin, GenerationContext, GenerateMutableSourceGameplayTags);
	}

	else
	{
		GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
	}

	if (bCacheNode)
	{
		FGeneratedData CacheData = FGeneratedData(Node, Result);
		GenerationContext.Generated.Add(Key, CacheData);
		GenerationContext.GeneratedNodes.Add(Node);
	}

	if (Result)
	{
		Result->SetMessageContext(Node);
	}

	return Result;
}

#undef LOCTEXT_NAMESPACE
