// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseMaterialSlotLibrary.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Assets/AssetTypes.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UObject/UnrealType.h"
#include "UObject/SoftObjectPath.h"
#include "VerseAssetEditorUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseMaterialSlotLibrary)

namespace VerseMaterialSlotLibraryPrivate
{
	/**
	 * Resolves the slot, raising a script error if it doesn't exist, so a typo in a test fails loudly rather than reading as
	 * "disabled".  Only material-typed properties count, the same slots GetMaterialSlotNames lists.
	 */
	static bool FindSlot(UObject* Owner, FName SlotName, UE::VerseAssetsEditor::FVerseAssetSlot& OutSlot)
	{
		if (Owner == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Owner is null"));
			return false;
		}

		if (!UE::VerseAssetsEditor::FindVerseAssetSlot(Owner, SlotName, OutSlot)
			|| !OutSlot.ObjectProperty->PropertyClass->IsChildOf<verse::material>())
		{
			OutSlot = UE::VerseAssetsEditor::FVerseAssetSlot();
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' has no Verse material slot named '%s'"),
				*Owner->GetPathName(), *SlotName.ToString()));
			return false;
		}

		return true;
	}
}

TArray<FName> UVerseMaterialSlotLibrary::GetMaterialSlotNames(UObject* Owner)
{
	return UE::VerseAssetsEditor::GetMaterialSlotNames(Owner);
}

FString UVerseMaterialSlotLibrary::GetSlotMaterial(UObject* Owner, FName SlotName)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	if (!VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot))
	{
		return FString();
	}

	verse::asset* Wrapper = Slot.GetWrapper();
	return Wrapper ? Wrapper->GetSoftObjectPtr().ToString() : FString();
}

UClass* UVerseMaterialSlotLibrary::GetSlotWrapperClass(UObject* Owner, FName SlotName)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	if (!VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot))
	{
		return nullptr;
	}

	const verse::asset* Wrapper = Slot.GetWrapper();
	return Wrapper ? Wrapper->GetClass() : nullptr;
}

bool UVerseMaterialSlotLibrary::SetSlotMaterial(UObject* Owner, FName SlotName, const FString& MaterialPath, bool bPreserveMatchingParameters)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	if (!VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot))
	{
		return false;
	}

	const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(MaterialPath));
	if (!AssetData.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No asset found at '%s'"), *MaterialPath));
		return false;
	}

	return UE::VerseAssetsEditor::SetSlotAsset(Slot, AssetData, bPreserveMatchingParameters);
}

bool UVerseMaterialSlotLibrary::HasEnabledSlotParameters(UObject* Owner, FName SlotName)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::HasEnabledParams(Slot.GetWrapper());
}

bool UVerseMaterialSlotLibrary::CanEnableSlotParameters(UObject* Owner, FName SlotName)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::FindParamsEnablingClass(Slot) != nullptr;
}

bool UVerseMaterialSlotLibrary::EnableSlotParameters(UObject* Owner, FName SlotName)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::EnableSlotParams(Slot);
}

bool UVerseMaterialSlotLibrary::ResetSlotParameters(UObject* Owner, FName SlotName)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::ResetSlotParams(Slot);
}

TArray<FName> UVerseMaterialSlotLibrary::GetSlotParameterNames(UObject* Owner, FName SlotName)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	if (!VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot))
	{
		return {};
	}

	return UE::VerseAssetsEditor::GetParamNames(Slot.GetWrapper());
}

bool UVerseMaterialSlotLibrary::GetSlotParameterValue(UObject* Owner, FName SlotName, FName ParameterName, FString& OutValue)
{
	OutValue.Reset();
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::GetParamValueAsText(Slot.GetWrapper(), ParameterName, OutValue);
}

bool UVerseMaterialSlotLibrary::SetSlotParameterValue(UObject* Owner, FName SlotName, FName ParameterName, const FString& Value)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::SetParamValueFromText(Slot, ParameterName, Value);
}

bool UVerseMaterialSlotLibrary::GetSlotColorParameterValue(UObject* Owner, FName SlotName, FName ParameterName, FLinearColor& OutValue)
{
	OutValue = FLinearColor::Black;
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::GetColorParamValue(Slot.GetWrapper(), ParameterName, OutValue);
}

bool UVerseMaterialSlotLibrary::SetSlotColorParameterValue(UObject* Owner, FName SlotName, FName ParameterName, const FLinearColor& Value)
{
	UE::VerseAssetsEditor::FVerseAssetSlot Slot;
	return VerseMaterialSlotLibraryPrivate::FindSlot(Owner, SlotName, Slot)
		&& UE::VerseAssetsEditor::SetColorParamValue(Slot, ParameterName, Value);
}
