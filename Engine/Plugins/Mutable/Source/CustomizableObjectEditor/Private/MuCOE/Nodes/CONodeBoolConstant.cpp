// Copyright Epic Games, Inc. All Rights Reserved.

#include "CONodeBoolConstant.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeBoolConstant)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void UCONodeBoolConstant::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);
	
	CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Bool);
}


FText UCONodeBoolConstant::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("NodeBoolConstant_NodeTitle", "Bool");
}


FLinearColor UCONodeBoolConstant::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Bool);
}


#undef LOCTEXT_NAMESPACE
