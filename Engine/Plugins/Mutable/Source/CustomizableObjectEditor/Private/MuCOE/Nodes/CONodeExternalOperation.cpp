// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeExternalOperation.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuR/External/Operation.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeExternalOperation::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	const UE::Mutable::FExternalOperation* Operation = OperationInstancedStruct.GetPtr<UE::Mutable::FExternalOperation>();
	const FName Name = Operation ? Operation->GetName() : CachedOperationName;
	
	if (TitleType == ENodeTitleType::ListView)
	{
		return FText::FromName(Name);
	}
	else
	{
		return FText::Format(LOCTEXT("External_NodeTitle", "{0}\nExternal"), FText::FromName(Name));
	}
}


FLinearColor UCONodeExternalOperation::GetNodeTitleColor() const
{
	const FName Category = UEdGraphSchema_CustomizableObject::GetPinCategoryName(OutputPin.Get()->PinType.PinCategory);
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(Category);
}


bool UCONodeExternalOperation::IsLoaded() const
{
	return OperationInstancedStruct.IsValid();
}


void UCONodeExternalOperation::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	const UE::Mutable::FExternalOperation* Operation = OperationInstancedStruct.GetPtr<UE::Mutable::FExternalOperation>();
	if (!Operation)
	{
		return;
	}
	
	// Inputs
	InputPins.Empty();
	
	for (TPair<FName, const UScriptStruct*> Pair : Operation->GetInputs())
	{
		UCONodeExtenalPinData* PinData = NewObject<UCONodeExtenalPinData>(this);
		PinData->Name = Pair.Key;
		
		const FName Category = UEdGraphSchema_CustomizableObject::GetPinCategoryName(Pair.Value);

		UEdGraphPin* Pin = CustomCreatePin(EGPD_Input, Category, Pair.Key, FText::FromName(Pair.Key), PinData);
		InputPins.Add(Pin);
	}

	// Output
	{
		const TPair<FName, const UScriptStruct*> Pair = Operation->GetOutput();

		UCONodeExtenalPinData* PinData = NewObject<UCONodeExtenalPinData>(this);
		PinData->Name = Pair.Key;

		const FName Category = UEdGraphSchema_CustomizableObject::GetPinCategoryName(Pair.Value);
		OutputPin = CustomCreatePin(EGPD_Output, Category, Pair.Key, FText::FromName(Pair.Key), PinData);
	}

	CachedOperationName = Operation->GetName();
}


#undef LOCTEXT_NAMESPACE
