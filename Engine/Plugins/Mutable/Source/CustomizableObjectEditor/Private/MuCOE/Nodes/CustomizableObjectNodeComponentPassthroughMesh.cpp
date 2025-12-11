// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentPassthroughMesh.h"

#include "CONodeMaterialBreak.h"
#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCO/LoadUtils.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/UnrealEditorPortabilityHelpers.h"
#include "ScopedTransaction.h"
#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByPosition.h"
#include "MVVM/ViewModels/OutlinerColumns/OutlinerColumnTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectNodeComponentPassthroughMesh)

class UCustomizableObjectNodeRemapPinsByName;
class UObject;


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void UCustomizableObjectNodeComponentPassthroughMesh::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);
	
	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::PinSkeletalMesh)
	{
		TArray<UEdGraphPin*> OldPins = Pins;
		for (UEdGraphPin* Pin : OldPins)
		{
			if (Pin->PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_MeshSection)
			{
				CustomRemovePin(*Pin);
			}
		}

		if (!SkeletalMeshPin.Get())
		{
			SkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh_Passthrough);
		}
	}
}


void UCustomizableObjectNodeComponentPassthroughMesh::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	SkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh_Passthrough);

	// Get old pins
	const TArray<UEdGraphPin*> AllPins = GetAllNonOrphanPins();
	
	// Regenerate the new pins from the old pins
	MaterialSlotOverridePins.Reset();
	for (const UEdGraphPin* OldPin : AllPins)
	{
		if (OldPin->Direction != EEdGraphPinDirection::EGPD_Input)
		{
			continue;
		}
		
		if (UCONodeComponentPassthroughMeshMaterialOverridePinData* PinData = Cast<UCONodeComponentPassthroughMeshMaterialOverridePinData>(GetPinData(*OldPin)))
		{
			// Use the same pin data as the old pin since the new one is a copy
			const UEdGraphPin* NewPin = CreateMaterialSlotOverridePin(PinData);
			MaterialSlotOverridePins.Add(NewPin);
		}
	}
}


bool UCustomizableObjectNodeComponentPassthroughMesh::IsExperimental() const
{
	return true;
}


bool UCustomizableObjectNodeComponentPassthroughMesh::HasPinViewer() const
{
	return true;
}


EAddPinNodeButtonLocation UCustomizableObjectNodeComponentPassthroughMesh::GetAddPinButtonNodeSide() const
{
	return EAddPinNodeButtonLocation::INPUT;
}


void UCustomizableObjectNodeComponentPassthroughMesh::AddPinFromUI()
{
	Super::AddPinFromUI();

	FScopedTransaction Transaction(LOCTEXT("UCustomizableObjectNodeComponentPassthroughMesh_AddPinFromNodeUITransaction", "Add Pin from Node UI"));
	Modify();

	UCONodeComponentPassthroughMeshMaterialOverridePinData* PinData = NewObject<UCONodeComponentPassthroughMeshMaterialOverridePinData>(this);
	
	if (const UEdGraphPin* NewPin = CreateMaterialSlotOverridePin(PinData))
	{		
		MaterialSlotOverridePins.Add(NewPin);
		GetGraph()->NotifyNodeChanged(this);
	}
}


bool UCustomizableObjectNodeComponentPassthroughMesh::CanPinBeRemoved(const UEdGraphPin& Pin) const
{
	const bool bCanPinBeRemoved = !Pin.LinkedTo.Num() && !Pin.bOrphanedPin;
	if (!bCanPinBeRemoved)
	{
		return false;
	}

	return IsMaterialSlotOverridePin(Pin);
}



bool UCustomizableObjectNodeComponentPassthroughMesh::CanRenamePin(const UEdGraphPin& Pin) const
{
	return IsMaterialSlotOverridePin(Pin) || Super::CanRenamePin(Pin);
}


EEditablePinNameBoxVisibilityPolicy UCustomizableObjectNodeComponentPassthroughMesh::GetEditablePinNameVisibilityPolicy(const UEdGraphPin& Pin) const
{
	if (IsMaterialSlotOverridePin(Pin))
	{
		return EEditablePinNameBoxVisibilityPolicy::ALWAYS_VISIBLE;
	}

	return Super::GetEditablePinNameVisibilityPolicy(Pin);
}


bool UCustomizableObjectNodeComponentPassthroughMesh::ShouldPinViewerShowPinEditableName(const UEdGraphPin& Pin) const
{
	if (IsMaterialSlotOverridePin(Pin))
	{
		return true;
	}

	return Super::ShouldPinViewerShowPinEditableName(Pin);
}


void UCustomizableObjectNodeComponentPassthroughMesh::SetPinEditableName(const UEdGraphPin& Pin, const FText& Value)
{
	if (IsMaterialSlotOverridePin(Pin))
	{
		if (UCONodeComponentPassthroughMeshMaterialOverridePinData* PinData = Cast<UCONodeComponentPassthroughMeshMaterialOverridePinData>(GetPinData(Pin)))
		{
			const FName NewName = FName{Value.ToString()};
			if (NewName != PinData->TargetMaterialSlotName)		
			{
				FScopedTransaction LocalTransaction(LOCTEXT("UCustomizableObjectNodeComponentPassthroughMesh_SetOverrideMaterialPinEditableNameTransaction", "Change OverrideMaterial PinName"));
				PinData->Modify();
				
				PinData->TargetMaterialSlotName = NewName;

				// Tell the listeners that this pin editable name has changed
				PinEditableNameChangedDelegate.Broadcast(Pin, Value);
			}
		}
	}
	else
	{
		Super::SetPinEditableName(Pin, Value);
	}
}


FText UCustomizableObjectNodeComponentPassthroughMesh::GetPinEditableName(const UEdGraphPin& Pin) const
{
	if (IsMaterialSlotOverridePin(Pin))
	{
		if (const UCONodeComponentPassthroughMeshMaterialOverridePinData* PinData = Cast<UCONodeComponentPassthroughMeshMaterialOverridePinData>(GetPinData(Pin)))
		{
			return FText::FromName(PinData->TargetMaterialSlotName);
		}
	}
	
	return Super::GetPinEditableName(Pin);	
}


bool UCustomizableObjectNodeComponentPassthroughMesh::IsMaterialSlotOverridePin(const UEdGraphPin& Pin) const
{
	return Pin.Direction == EEdGraphPinDirection::EGPD_Input && Pin.PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_Material;
}


UCustomizableObjectNodeRemapPins* UCustomizableObjectNodeComponentPassthroughMesh::CreateRemapPinsDefault() const
{
	return Super::CreateRemapPinsByPosition();
}


bool UCustomizableObjectNodeComponentPassthroughMesh::CustomRemovePin(UEdGraphPin& Pin)
{
	MaterialSlotOverridePins.Remove(&Pin);
	return Super::CustomRemovePin(Pin);
}


UEdGraphPin* UCustomizableObjectNodeComponentPassthroughMesh::CreateMaterialSlotOverridePin(UCONodeComponentPassthroughMeshMaterialOverridePinData* InPinData)
{
	return CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, TEXT("Override Material"), LOCTEXT("OverrideMaterial", "Override Material"), InPinData);
}


FText UCustomizableObjectNodeComponentPassthroughMesh::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("ComponentPassthroughMesh", "Passthrough Skeletal Mesh Component");
}


FText UCustomizableObjectNodeComponentPassthroughMesh::GetTooltipText() const
{
	return LOCTEXT("ComponentPassthroughMesh_Tooltip", "Define a new object component based on a Skeletal Mesh.");
}


#undef LOCTEXT_NAMESPACE

