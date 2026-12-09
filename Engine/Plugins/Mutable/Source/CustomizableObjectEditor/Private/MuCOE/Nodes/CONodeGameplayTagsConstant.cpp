// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuCOE/Nodes/CONodeGameplayTagsConstant.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeGameplayTagsConstant)

class UCustomizableObjectNodeRemapPins;

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void UCONodeGameplayTagsConstant::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_GameplayTags);
}


FText UCONodeGameplayTagsConstant::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("Gameplay_Tags_Constant", "Gameplay Tags");
}


FLinearColor UCONodeGameplayTagsConstant::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_GameplayTags);
}


FText UCONodeGameplayTagsConstant::GetTooltipText() const
{
	return LOCTEXT("Gameplay_Tags_Constant_Tooltip", "Define a set of Gameplay Tags that does not change at runtime.");
}


#undef LOCTEXT_NAMESPACE
