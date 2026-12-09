// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuCOE/Nodes/CONodeGameplayTagsAppend.h"

#include "EdGraph/EdGraph.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByPosition.h"
#include "ScopedTransaction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeGameplayTagsAppend)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeGameplayTagsAppend::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("NodeGameplayTagsAppend_NodeTitle", "Gameplay Tags Append");
}


FLinearColor UCONodeGameplayTagsAppend::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_GameplayTags);
}


FText UCONodeGameplayTagsAppend::GetTooltipText() const
{
	return LOCTEXT("NodeGameplayTagsAppend_NodeTooltip", "Outputs every Gameplay Tag found in any of the inputs. Inputs that are not connected are ignored.");
}


EAddPinNodeButtonLocation UCONodeGameplayTagsAppend::GetAddPinButtonNodeSide() const
{
	return EAddPinNodeButtonLocation::INPUT;
}


void UCONodeGameplayTagsAppend::AddPinFromUI()
{
	Super::AddPinFromUI();

	FScopedTransaction Transaction(LOCTEXT("NodeGameplayTagsAppend_AddPinFromNodeUITransaction", "Add Pin from Node UI"));
	Modify();

	if (const UEdGraphPin* NewInputPin = CreateInputPin(InputPinReferences.Num()))
	{
		InputPinReferences.Add(NewInputPin);
		GetGraph()->NotifyNodeChanged(this);
	}
}


bool UCONodeGameplayTagsAppend::CanPinBeRemoved(const UEdGraphPin& Pin) const
{
	return Pin.Direction == EGPD_Input && InputPinReferences.Contains(&Pin) && InputPinReferences.Num() > MinInputPinCount && !Pin.bOrphanedPin && !Pin.LinkedTo.Num();
}


bool UCONodeGameplayTagsAppend::CustomRemovePin(UEdGraphPin& Pin)
{
	const FEdGraphPinReference PinReference(&Pin);
	const bool bCouldRemovePin = Super::CustomRemovePin(Pin);
	if (bCouldRemovePin && InputPinReferences.Remove(PinReference))
	{
		ReconstructNode(CreateRemapPinsDefault());
	}

	return bCouldRemovePin;
}


UEdGraphPin* UCONodeGameplayTagsAppend::CreateInputPin(int32 Index)
{
	const FName PinTypeName = UEdGraphSchema_CustomizableObject::GetPinCategoryName(UEdGraphSchema_CustomizableObject::PC_GameplayTags);
	const FText PinName = FText::Format(INVTEXT("{0} {1}"), FText::FromName(PinTypeName), FText::AsNumber(Index));
	return CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_GameplayTags, *PinName.ToString(), PinName);
}


UCustomizableObjectNodeRemapPins* UCONodeGameplayTagsAppend::CreateRemapPinsDefault() const
{
	return Super::CreateRemapPinsByPosition();
}


void UCONodeGameplayTagsAppend::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	const int32 NumInputPins = FMath::Max(MinInputPinCount, InputPinReferences.Num());

	InputPinReferences.Reset();
	for (int32 PinIndex = 0; PinIndex < NumInputPins; ++PinIndex)
	{
		InputPinReferences.Add(CreateInputPin(PinIndex));
	}

	CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_GameplayTags, TEXT("Result"), LOCTEXT("Result", "Result"));
}

#undef LOCTEXT_NAMESPACE
