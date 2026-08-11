// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeConditional.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNodeEnumParameter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeConditional)

class UCustomizableObjectNodeRemapPins;

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeConditional::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return FText::Format(LOCTEXT("NodeConditional_Title", "{0} Conditional"), UEdGraphSchema_CustomizableObject::GetPinCategoryFriendlyName(GetCategory()));
}


FLinearColor UCONodeConditional::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(GetCategory());
}


FText UCONodeConditional::GetTooltipText() const
{
	return LOCTEXT("NodeConditional_Tooltip", "Change the resulting value depending on the connected conditional evaluates to.");
}


FName UCONodeConditional::GetCategory() const
{
	return PinType;
}


void UCONodeConditional::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);
	
	// Inputs
	ConditionPinReference = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Bool);
	TrueOptionPinReference = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, GetCategory(), FName("True"), FText(INVTEXT("True")));
	FalseOptionPinReference = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, GetCategory(), FName("False"), FText(INVTEXT("False")));

	// Outputs
	CustomCreatePin(EEdGraphPinDirection::EGPD_Output, GetCategory());
}


const UCONodeConditional* CastConditional(const UEdGraphNode* Node, FName Type)
{
	const UCONodeConditional* NodeConditional = Cast<const UCONodeConditional>(Node);
	return NodeConditional && NodeConditional->PinType == Type ? NodeConditional : nullptr;
}


UCONodeConditional* CastConditional(UEdGraphNode* Node, FName Type)
{
	UCONodeConditional* NodeConditional = Cast<UCONodeConditional>(Node);
	return NodeConditional && NodeConditional->PinType == Type ? NodeConditional : nullptr;
}

#undef LOCTEXT_NAMESPACE
