// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeBoolAnd.h"

#include "EdGraph/EdGraphNode.h"
#include "Internationalization/Internationalization.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeBoolAnd)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeBoolAnd::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("NodeBoolAnd_NodeTitle", "Bool AND");
}


FLinearColor UCONodeBoolAnd::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Bool);
}


FText UCONodeBoolAnd::GetTooltipText() const
{
	return LOCTEXT("NodeBoolAnd_NodeTooltip", "Returns true or false depending on the result of the boolean AND of the input values.");
}


void UCONodeBoolAnd::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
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
