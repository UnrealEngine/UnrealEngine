// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodePrimitiveConstant.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodePrimitiveConstant)


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodePrimitiveConstant::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("PrimitiveConstant_NodeTitle", "Primitive");
}


FLinearColor UCONodePrimitiveConstant::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Primitive);
}


FText UCONodePrimitiveConstant::GetTooltipText() const
{
	return LOCTEXT("PrimitiveConstant_Tooltip", "Define a constant primitive made of a single primitive.");
}


void UCONodePrimitiveConstant::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	OutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Primitive);
}

#undef LOCTEXT_NAMESPACE
