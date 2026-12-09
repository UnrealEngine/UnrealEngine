// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CharacterMaterialOverridesToolCustomization.h"

#include "Algo/Find.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "Templates/Tuple.h"
#include "Tools/CharacterMaterialOverridesInteractiveTool.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialOverridesToolCustomization"

TSharedRef<IDetailCustomization> FCharacterMaterialOverridesToolCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialOverridesToolCustomization>();
}

void FCharacterMaterialOverridesToolCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	if (Objects.Num() != 1)
	{
		return;
	}

	UCharacterMaterialOverridesInteractiveToolProperties* Properties = Cast<UCharacterMaterialOverridesInteractiveToolProperties>(Objects[0].Get());
	if (!Properties)
	{
		return;
	}

	const TSharedRef<IPropertyHandle> StateHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UCharacterMaterialOverridesInteractiveToolProperties, State));
	DetailBuilder.HideProperty(StateHandle);
	const TSharedPtr<IPropertyHandle> OverridesHandle = StateHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialOverrideState, Overrides));
	const TSharedPtr<IPropertyHandleArray> OverridesArray = OverridesHandle.IsValid() ? OverridesHandle->AsArray() : nullptr;
	if (!OverridesArray.IsValid())
	{
		return;
	}

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Material Overrides"));
	TMap<FName, IDetailGroup*> MeshGroups;
	const TWeakObjectPtr<UCharacterMaterialOverridesInteractiveToolProperties> WeakProperties = Properties;
	const bool bStartExpanded = true;
	const bool bAdvanced = false;
	for (const FCharacterMaterialOverrideSlotInfo& SlotInfo : Properties->AvailableSlots)
	{
		const FCharacterMaterialMeshSlot& Slot = SlotInfo.Slot;
		const FCharacterMaterialOverride* Override = Algo::FindBy(Properties->State.Overrides, MakeTuple(Slot.MeshName, Slot.MaterialSlotName),
			[](const FCharacterMaterialOverride& Entry)
			{
				return MakeTuple(Entry.Slot.MeshName, Entry.Slot.MaterialSlotName);
			});
		if (!Override)
		{
			continue;
		}

		const int32 OverrideIndex = static_cast<int32>(Override - Properties->State.Overrides.GetData());
		const TSharedRef<IPropertyHandle> EntryHandle = OverridesArray->GetElement(OverrideIndex);
		const TSharedPtr<IPropertyHandle> EnabledHandle = EntryHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialOverride, bEnabled));
		const TSharedPtr<IPropertyHandle> MaterialHandle = EntryHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialOverride, Material));
		const TSharedPtr<IPropertyHandle> InheritHandle = EntryHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialOverride, bInheritParameters));
		if (!EnabledHandle.IsValid() || !MaterialHandle.IsValid() || !InheritHandle.IsValid())
		{
			continue;
		}

		IDetailGroup*& MeshGroup = MeshGroups.FindOrAdd(Slot.MeshName);
		if (!MeshGroup)
		{
			MeshGroup = &Category.AddGroup(Slot.MeshName, FText::FromName(Slot.MeshName), bAdvanced, bStartExpanded);
		}
		IDetailGroup& SlotGroup = MeshGroup->AddGroup(Slot.MaterialSlotName, SlotInfo.Label, bStartExpanded);
		const TAttribute<bool> HasOverride = TAttribute<bool>::CreateLambda([WeakProperties, OverrideIndex]()
		{
			const UCharacterMaterialOverridesInteractiveToolProperties* CurrentProperties = WeakProperties.Get();
			return CurrentProperties && CurrentProperties->State.Overrides.IsValidIndex(OverrideIndex)
				&& !CurrentProperties->State.Overrides[OverrideIndex].Material.IsNull();
		});

		IDetailPropertyRow& EnabledRow = SlotGroup.AddPropertyRow(EnabledHandle.ToSharedRef());
		EnabledRow.OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateLambda([](TSharedPtr<IPropertyHandle> Handle)
			{
				bool bEnabled = true;
				return Handle->GetValue(bEnabled) == FPropertyAccess::Success && !bEnabled;
			}),
			FResetToDefaultHandler::CreateLambda([](TSharedPtr<IPropertyHandle> Handle)
			{
				const bool bEnabled = true;
				Handle->SetValue(bEnabled);
			})));

		IDetailPropertyRow& MaterialRow = SlotGroup.AddPropertyRow(MaterialHandle.ToSharedRef());
		MaterialRow.DisplayName(LOCTEXT("OverrideMaterial", "Override Material"));
		// These catalog rows have no corresponding CDO array element to supply a native reset value.
		MaterialRow.OverrideResetToDefault(FResetToDefaultOverride::Create(HasOverride, FSimpleDelegate::CreateLambda([MaterialHandle]()
		{
			MaterialHandle->SetValueFromFormattedString(TEXT("None"));
		})));

		IDetailPropertyRow& InheritRow = SlotGroup.AddPropertyRow(InheritHandle.ToSharedRef());
		InheritRow.OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateLambda([](TSharedPtr<IPropertyHandle> Handle)
			{
				bool bInheritParameters = false;
				return Handle->GetValue(bInheritParameters) == FPropertyAccess::Success && bInheritParameters;
			}),
			FResetToDefaultHandler::CreateLambda([](TSharedPtr<IPropertyHandle> Handle)
			{
				const bool bInheritParameters = false;
				Handle->SetValue(bInheritParameters);
			})));
	}
}

#undef LOCTEXT_NAMESPACE
