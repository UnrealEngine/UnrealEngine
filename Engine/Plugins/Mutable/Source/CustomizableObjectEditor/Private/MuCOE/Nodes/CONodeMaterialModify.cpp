// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeMaterialModify.h"

#include "DetailsViewArgs.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


bool UCONodeMaterialModifyRemapPins::Equal(const UCustomizableObjectNode& Node, const UEdGraphPin& OldPin, const UEdGraphPin& NewPin) const
{
	UCONodeMaterialModifyPinData* OldPinData = Cast<UCONodeMaterialModifyPinData>(Node.GetPinData(OldPin));
	UCONodeMaterialModifyPinData* NewPinData = Cast<UCONodeMaterialModifyPinData>(Node.GetPinData(NewPin));

	if (OldPinData && NewPinData)
	{
		return OldPin.Direction == NewPin.Direction && OldPinData->VariableData.Type == NewPinData->VariableData.Type && OldPinData->VariableData.Id == NewPinData->VariableData.Id;
	}
	else
	{
		return Super::Equal(Node, OldPin, NewPin);
	}
}


FText UCONodeMaterialModify::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("ModifyMaterialNodeTitle","Modify Material");
}


FLinearColor UCONodeMaterialModify::GetNodeTitleColor() const
{
	return GetDefault<UEdGraphSchema_CustomizableObject>()->GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Material);
}


FText UCONodeMaterialModify::GetTooltipText() const
{
	return LOCTEXT("ModifyMaterialNodeTooltip","Modifys a new material instance from the Reference Material.");
}


void UCONodeMaterialModify::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	// Input Material Pin
	const FName Type = UEdGraphSchema_CustomizableObject::PC_Material;
	const FName PinName = UEdGraphSchema_CustomizableObject::GetPinCategoryName(Type);
	const FText PinFriendlyName = UEdGraphSchema_CustomizableObject::GetPinCategoryFriendlyName(Type);
	
	UEdGraphPin* InputMaterialPin = CustomCreatePin(EGPD_Input, Type, PinName);
	InputMaterialPin->PinFriendlyName = PinFriendlyName;

	MaterialPinRef = FEdGraphPinReference(InputMaterialPin);

	//Output Material Pin
	UEdGraphPin* OutputMaterialPin = CustomCreatePin(EGPD_Output, Type, PinName);
	OutputMaterialPin->PinFriendlyName = PinFriendlyName;

	// Parameter Pins
	// Get old pins
	TArray<UEdGraphPin*> InputPins = GetAllNonOrphanPins();

	// Regenerate the new pins from the old pin's pindata which may have changed
	for (const UEdGraphPin* Pin : InputPins)
	{
		if (Pin->Direction == EEdGraphPinDirection::EGPD_Input)
		{
			if (UCONodeMaterialModifyPinData* PinData = Cast<UCONodeMaterialModifyPinData>(GetPinData(*Pin)))
			{
				// Use the same pin data as the old pin since the new one is a copy
				UEdGraphPin* NewPin = CustomCreatePin(EGPD_Input, PinData->VariableData.Type, PinData->VariableData.Name, PinData);

				if (PinData->LayerIndex == 0)
				{
					NewPin->PinFriendlyName = FText::Format(LOCTEXT("BackgroundLayerText","{0} - Background"), FText::FromName(PinData->VariableData.Name));
				}
				else if (PinData->LayerIndex > 0)
				{
					NewPin->PinFriendlyName = FText::Format(LOCTEXT("LayerText", "{0} - Layer {1}"), FText::FromName(PinData->VariableData.Name), FText::FromString(FString::FromInt(PinData->LayerIndex)));
				}
			}
		}
	}
}


TSharedPtr<IDetailsView> UCONodeMaterialModify::CustomizePinDetails(const UEdGraphPin& Pin) const
{
	if (UCONodeMaterialModifyPinData* PinData = Cast<UCONodeMaterialModifyPinData>(GetPinData(Pin)))
	{
		FPropertyEditorModule& EditModule = FModuleManager::Get().GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bHideSelectionTip = true;

		const TSharedRef<IDetailsView> SettingsView = EditModule.CreateDetailView(DetailsViewArgs);
		SettingsView->SetObject(PinData);

		return SettingsView;
	}
	else
	{
		return nullptr;
	}
}


bool UCONodeMaterialModify::HasPinViewer() const
{
	return true;
}


EAddPinNodeButtonLocation UCONodeMaterialModify::GetAddPinButtonNodeSide() const
{
	return EAddPinNodeButtonLocation::INPUT;
}


UCustomizableObjectNodeRemapPins* UCONodeMaterialModify::CreateRemapPinsDefault() const
{
	return NewObject<UCONodeMaterialModifyRemapPins>();
}


TArray<FName> UCONodeMaterialModify::GetAllowedPinViewerCreationTypes() const
{
	return { GetDefault<UEdGraphSchema_CustomizableObject>()->PC_Texture,
		GetDefault<UEdGraphSchema_CustomizableObject>()->PC_PassthroughTexture,
		GetDefault<UEdGraphSchema_CustomizableObject>()->PC_Color,
		GetDefault<UEdGraphSchema_CustomizableObject>()->PC_Float };
}


void UCONodeMaterialModify::AddPinFromUI()
{
	Super::AddPinFromUI();

	FScopedTransaction Transaction(LOCTEXT("CONodeMaterialModify_AddPinFromNodeUITransaction", "Add Pin from Node UI"));
	Modify();

	const FName NewPinCategory = UEdGraphSchema_CustomizableObject::PC_Float;

	UCONodeMaterialModifyPinData* PinData = NewObject<UCONodeMaterialModifyPinData>(this);
	PinData->VariableData.Name = "NewPin";
	PinData->VariableData.Type = NewPinCategory;
	PinData->VariableData.Id = FGuid::NewGuid();

	if (CustomCreatePin(EEdGraphPinDirection::EGPD_Input, NewPinCategory, "NewPin", PinData))
	{
		GetGraph()->NotifyNodeChanged(this);
	}
}


bool UCONodeMaterialModify::CanPinBeRemoved(const UEdGraphPin& Pin) const
{
	return Pin.Direction == EGPD_Input && !Pin.LinkedTo.Num() && !Pin.bOrphanedPin && &Pin != MaterialPinRef.Get();
}


FName UCONodeMaterialModify::GetPinParameterName(const UEdGraphPin& Pin) const
{
	return GetPinData<UCONodeMaterialModifyPinData>(Pin).VariableData.Name;
}


int32 UCONodeMaterialModify::GetPinParameterLayerIndex(const UEdGraphPin& Pin) const
{
	return GetPinData<UCONodeMaterialModifyPinData>(Pin).LayerIndex;
}


bool UCONodeMaterialModify::IsExperimental() const
{
	return true;
}


#undef LOCTEXT_NAMESPACE