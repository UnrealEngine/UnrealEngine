// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeBoolOr.h"

#include "EdGraph/EdGraphNode.h"
#include "Internationalization/Internationalization.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeBoolOr)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeBoolOr::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("NodeBoolOr_NodeTitle", "Bool OR");
}


FLinearColor UCONodeBoolOr::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Bool);
}


FText UCONodeBoolOr::GetTooltipText() const
{
	return LOCTEXT("NodeBoolOr_NodeTooltip", "Returns true or false depending on the result of the boolean OR of the input values.");
}


void UCONodeBoolOr::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);
	
	// Inputs
	UEdGraphPin* InputPinRef = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Bool);
	InputPinRef->PinType.ContainerType = EPinContainerType::Array;
	InputBoolPinReference = InputPinRef;
	
	// Output
	CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Bool);
}

#undef LOCTEXT_NAMESPACE
