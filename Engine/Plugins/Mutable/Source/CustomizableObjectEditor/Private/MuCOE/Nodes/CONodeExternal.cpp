// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeExternal.h"

#include "SCONodeExternal.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuR/External/TextureAdapter.h"
#include "MuR/External/MeshAdapter.h"
#include "MuR/External/Operation.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeExternal::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	const UE::Mutable::FExternalOperation* Operation = OperationInstancedStruct.GetPtr<UE::Mutable::FExternalOperation>();
	const FName Name = Operation ? Operation->GetName() : CachedOperationName;
	
	if (TitleType == ENodeTitleType::ListView)
	{
		return FText::FromName(Name);
	}
	else
	{
		return FText::Format(LOCTEXT("Extension_Name", "{0}\nExternal"), FText::FromName(Name));
	}
}


FLinearColor UCONodeExternal::GetNodeTitleColor() const
{
	const FName Category = UEdGraphSchema_CustomizableObject::GetPinCategoryName(OutputPin.Get()->PinType.PinCategory);
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(Category);
}


TSharedPtr<SGraphNode> UCONodeExternal::CreateVisualWidget()
{
	return SNew(SCONodeExternal, this);
}


void UCONodeExternal::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	const UE::Mutable::FExternalOperation* Operation = OperationInstancedStruct.GetPtr<UE::Mutable::FExternalOperation>();
	if (!Operation)
	{
		return;
	}
	
	// Inputs
	for (TPair<FName, const UScriptStruct*> Pair : Operation->GetInputs())
	{
		UCONodeExtensionPinData* PinData = NewObject<UCONodeExtensionPinData>(this);
		PinData->Name = Pair.Key;
		
		const FName Category = UEdGraphSchema_CustomizableObject::GetPinCategoryName(Pair.Value);

		UEdGraphPin* Pin = CustomCreatePin(EGPD_Input, Category, Pair.Key, PinData);
		InputPins.Add(Pin);
	}

	// Output
	{
		const TPair<FName, const UScriptStruct*> Pair = Operation->GetOutput();

		UCONodeExtensionPinData* PinData = NewObject<UCONodeExtensionPinData>(this);
		PinData->Name = Pair.Key;

		const FName Category = UEdGraphSchema_CustomizableObject::GetPinCategoryName(Pair.Value);
		OutputPin = CustomCreatePin(EGPD_Output, Category, Pair.Key, PinData);
	}

	CachedOperationName = Operation->GetName();
}


#undef LOCTEXT_NAMESPACE
