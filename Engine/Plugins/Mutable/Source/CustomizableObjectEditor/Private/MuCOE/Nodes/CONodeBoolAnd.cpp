// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeBoolAnd.h"

#include "ScopedTransaction.h"
#include "EdGraph/EdGraphNode.h"
#include "Internationalization/Internationalization.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByPosition.h"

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


EAddPinNodeButtonLocation UCONodeBoolAnd::GetAddPinButtonNodeSide() const
{
	return EAddPinNodeButtonLocation::INPUT;
}


void UCONodeBoolAnd::AddPinFromUI()
{
	Super::AddPinFromUI();

	FScopedTransaction Transaction(LOCTEXT("NodeBoolAnd_AddPinFromNodeUITransaction", "Add Pin from Node UI"));
	Modify();
	
	if (const UEdGraphPin* NewBoolInputPin = CreateBoolInputPin(InputBoolPinReferences.Num()))
	{
		InputBoolPinReferences.Add(NewBoolInputPin);
		GetGraph()->NotifyNodeChanged(this);
	}
}


bool UCONodeBoolAnd::CanPinBeRemoved(const UEdGraphPin& Pin) const
{
	return IsInputBoolPin(Pin) && InputBoolPinReferences.Contains(&Pin) && InputBoolPinReferences.Num() > MinInputPinCount && !Pin.bOrphanedPin && !Pin.LinkedTo.Num();
}


bool UCONodeBoolAnd::CustomRemovePin(UEdGraphPin& Pin)
{
	const FEdGraphPinReference InPinReference (&Pin);
	const bool bCouldRemovePin = Super::CustomRemovePin(Pin);
	if (bCouldRemovePin && InputBoolPinReferences.Remove(InPinReference))
	{
		check(IsInputBoolPin(Pin));
		ReconstructNode(CreateRemapPinsDefault());
	}
	return bCouldRemovePin;
}


bool UCONodeBoolAnd::IsInputBoolPin(const UEdGraphPin& Pin) const
{
	return Pin.Direction == EEdGraphPinDirection::EGPD_Input && Pin.PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_Bool;
}


UEdGraphPin* UCONodeBoolAnd::CreateBoolInputPin(const uint16& Index)
{
	const FName PinTypeName = UEdGraphSchema_CustomizableObject::GetPinCategoryName(UEdGraphSchema_CustomizableObject::PC_Bool);
	const FText PinName = FText::Format(INVTEXT("{0} {1}"), FText::FromName(PinTypeName), FText::AsNumber(Index));
	return CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Bool, *PinName.ToString(), PinName);
}


UCustomizableObjectNodeRemapPins* UCONodeBoolAnd::CreateRemapPinsDefault() const
{
	return Super::CreateRemapPinsByPosition();
}


void UCONodeBoolAnd::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	const uint16 InputBoolPinReferencesCount = InputBoolPinReferences.Num();
	const uint16 PinsToSpawnCount = FMath::Max(MinInputPinCount, InputBoolPinReferencesCount);
	
	InputBoolPinReferences.Reset();
	for (uint16 BoolPinIndex = 0; BoolPinIndex < PinsToSpawnCount ; ++BoolPinIndex)
	{
		UEdGraphPin* GeneratedPin = CreateBoolInputPin(BoolPinIndex);
		InputBoolPinReferences.Add(GeneratedPin);
	}

	// Output
	CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Bool);
}

#undef LOCTEXT_NAMESPACE
