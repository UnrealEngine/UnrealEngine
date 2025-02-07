// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeStringConstant.h"

#include "Editor.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "Subsystems/AssetEditorSubsystem.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectNodeStringConstant"


FText UCustomizableObjectNodeStringConstant::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("ConstantStringNodeTitle", "String");
}


FText UCustomizableObjectNodeStringConstant::GetTooltipText() const
{
	return LOCTEXT("ConstantStringNodeTooltip", "String Node");
}


FLinearColor UCustomizableObjectNodeStringConstant::GetNodeTitleColor() const
{
	return FLinearColor(0.7f, 0.01f, 0.66f);
}


bool UCustomizableObjectNodeStringConstant::GetCanRenameNode() const
{
	return false;
}


void UCustomizableObjectNodeStringConstant::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	const UEdGraphSchema_CustomizableObject* Schema = GetDefault<UEdGraphSchema_CustomizableObject>();

	UEdGraphPin* ValuePin = CustomCreatePin(EGPD_Output, Schema->PC_String, FName("Value"));
	ValuePin->bDefaultValueIsIgnored = true;
}

#undef LOCTEXT_NAMESPACE