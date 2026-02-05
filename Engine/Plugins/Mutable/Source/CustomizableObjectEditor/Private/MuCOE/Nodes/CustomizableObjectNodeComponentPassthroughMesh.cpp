// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentPassthroughMesh.h"

#include "CONodeMaterialBreak.h"
// #include "PropertyEditorModule.h"
#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCO/LoadUtils.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/UnrealEditorPortabilityHelpers.h"
#include "ScopedTransaction.h"
#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByPosition.h"
#include "MVVM/ViewModels/OutlinerColumns/OutlinerColumnTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectNodeComponentPassthroughMesh)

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
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::PassthroughSkeletalMeshComponentOverrideSubtypeFix)
	{
		// Set the subcategory of the pins that do require one defined. We use the "Override" one as that is the behaviour the pins had before the option to make them able to be set as "overlay" was added.
		for (FEdGraphPinReference MaterialPinReference : MaterialSlotPins)
		{
			UEdGraphPin* MaterialPin = MaterialPinReference.Get();
			if (!MaterialPin)
			{
				checkNoEntry();
				continue;
			}
			
			MaterialPin->PinType.PinSubCategory = UEdGraphSchema_CustomizableObject::PSC_Material_Override;
			MaterialPin->PinFriendlyName = FText::FromString("Override Material");
			MaterialPin->PinName = FName("Override Material");
		}
	}
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::PassthroughSkeletalMeshComponentComponentMaterialOverride)
	{
		// Add an overlay material pin after the PassthroughSkeletalMeshPin so it gets to be on top of the Material Override/Overlay pins.
		
		const UEdGraphPin* PassthroughSkeletalMeshPin = SkeletalMeshPin.Get();
		const int32 PassthroughMeshPinIndex = Pins.IndexOfByKey(PassthroughSkeletalMeshPin);
		
		check(PassthroughMeshPinIndex != INDEX_NONE);
		
		UEdGraphPin* NewMaterialOverlayPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, "Overlay Material" , FText::FromString("Overlay Material"));
		Pins.Remove(NewMaterialOverlayPin);
		Pins.Insert(NewMaterialOverlayPin, PassthroughMeshPinIndex + 1);
		
		OverlayMaterialPin = NewMaterialOverlayPin;
	}
}


void UCustomizableObjectNodeComponentPassthroughMesh::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	SkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh_Passthrough);
	
	OverlayMaterialPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, "Overlay Material" , FText::FromString("Overlay Material"), nullptr);
	
	// Get old pins
	const TArray<UEdGraphPin*> AllPins = GetAllNonOrphanPins();
	
	// Regenerate the new pins from the old pins
	MaterialSlotPins.Reset();
	for (const UEdGraphPin* OldPin : AllPins)
	{
		check(OldPin)
		
		if (OldPin->Direction != EEdGraphPinDirection::EGPD_Input)
		{
			continue;
		}
		
		if (UCONodeComponentPassthroughMeshMaterialPinData* OldPinData = Cast<UCONodeComponentPassthroughMeshMaterialPinData>(GetPinData(*OldPin)))
		{
			UCONodeComponentPassthroughMeshMaterialPinData* PinData = NewObject<UCONodeComponentPassthroughMeshMaterialPinData>(this);
			PinData->TargetMaterialSlotName = OldPinData->TargetMaterialSlotName;
			
			// The SubCategory could have changed after a node refresh
			const FName OldPinSubCategory = OldPin->PinType.PinSubCategory;
			
			// Use the same pin data as the old pin since the new one is a copy
			const UEdGraphPin* NewPin = CreateMaterialSlotPin(OldPinSubCategory, PinData);
			MaterialSlotPins.Add(NewPin);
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

	UCONodeComponentPassthroughMeshMaterialPinData* PinData = NewObject<UCONodeComponentPassthroughMeshMaterialPinData>(this);
	
	// By default create Override subtype pins
	if (const UEdGraphPin* NewPin = CreateMaterialSlotPin(UEdGraphSchema_CustomizableObject::PSC_Material_Override, PinData))
	{		
		MaterialSlotPins.Add(NewPin);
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

	return IsMaterialSlotPin(Pin);
}



bool UCustomizableObjectNodeComponentPassthroughMesh::CanRenamePin(const UEdGraphPin& Pin) const
{
	return IsMaterialSlotPin(Pin) || Super::CanRenamePin(Pin);
}


EEditablePinNameBoxVisibilityPolicy UCustomizableObjectNodeComponentPassthroughMesh::GetEditablePinNameVisibilityPolicy(const UEdGraphPin& Pin) const
{
	if (IsMaterialSlotPin(Pin))
	{
		return EEditablePinNameBoxVisibilityPolicy::ALWAYS_VISIBLE;
	}

	return Super::GetEditablePinNameVisibilityPolicy(Pin);
}


bool UCustomizableObjectNodeComponentPassthroughMesh::ShouldPinViewerShowPinEditableName(const UEdGraphPin& Pin) const
{
	if (IsMaterialSlotPin(Pin))
	{
		return true;
	}

	return Super::ShouldPinViewerShowPinEditableName(Pin);
}


void UCustomizableObjectNodeComponentPassthroughMesh::SetPinEditableName(const UEdGraphPin& Pin, const FText& Value)
{
	if (IsMaterialSlotPin(Pin))
	{
		if (UCONodeComponentPassthroughMeshMaterialPinData* PinData = CastChecked<UCONodeComponentPassthroughMeshMaterialPinData>(GetPinData(Pin)))
		{
			const FName NewName = FName{Value.ToString()};
			if (NewName != PinData->TargetMaterialSlotName)		
			{
				FScopedTransaction LocalTransaction(LOCTEXT("UCustomizableObjectNodeComponentPassthroughMesh_SetMaterialPinEditableNameTransaction", "Change Material PinName"));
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
	if (IsMaterialSlotPin(Pin))
	{
		if (const UCONodeComponentPassthroughMeshMaterialPinData* PinData = Cast<UCONodeComponentPassthroughMeshMaterialPinData>(GetPinData(Pin)))
		{
			return FText::FromName(PinData->TargetMaterialSlotName);
		}
	}
	
	return Super::GetPinEditableName(Pin);	
}


bool UCustomizableObjectNodeComponentPassthroughMesh::IsMaterialSlotPin(const UEdGraphPin& Pin) const
{
	return MaterialSlotPins.Contains(&Pin);
}


UCustomizableObjectNodeRemapPins* UCustomizableObjectNodeComponentPassthroughMesh::CreateRemapPinsDefault() const
{
	return NewObject<UCustomizableObjectNodeRemapPinsByPosition>();
}


bool UCustomizableObjectNodeComponentPassthroughMesh::CustomRemovePin(UEdGraphPin& Pin)
{
	MaterialSlotPins.Remove(&Pin);
	return Super::CustomRemovePin(Pin);
}


TArray<FName> UCustomizableObjectNodeComponentPassthroughMesh::GetPinAllowedSubTypes(const UEdGraphPin& Pin) const
{
	if (IsMaterialSlotPin(Pin))
	{
		const TArray<FName> PinAllowedSubTypes =  {
			UEdGraphSchema_CustomizableObject::PSC_Material_Overlay, 
			UEdGraphSchema_CustomizableObject::PSC_Material_Override
		};
		return PinAllowedSubTypes;
	}
	
	return Super::GetPinAllowedSubTypes(Pin);
}


UEdGraphPin* UCustomizableObjectNodeComponentPassthroughMesh::CreateMaterialSlotPin(const FName& PinSubCategory, UCONodeComponentPassthroughMeshMaterialPinData* InPinData)
{
	const FName NewPinName = UEdGraphSchema_CustomizableObject::GetPinSubCategoryName(PinSubCategory);
	const FText NewPinFriendlyName =  FText::FromString( UEdGraphSchema_CustomizableObject::GetPinSubCategoryFriendlyName(PinSubCategory).ToString() + " Material");
	
	UEdGraphPin* NewMaterialPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, NewPinName, NewPinFriendlyName, InPinData);
	NewMaterialPin->PinType.PinSubCategory = PinSubCategory;
	return NewMaterialPin;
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

