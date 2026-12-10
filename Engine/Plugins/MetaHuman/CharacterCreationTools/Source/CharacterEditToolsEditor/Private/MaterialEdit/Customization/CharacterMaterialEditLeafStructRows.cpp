// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditLeafStructRows.h"

#include "DetailWidgetRow.h"
#include "Engine/Texture2D.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "MaterialEdit/Widgets/STextureSelectionComboBox.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditParameterDetails"

namespace
{
	/** Replaces a mapped selection state with tool-only preset/custom controls; unmapped states keep the ordinary row. */
	bool AddTextureSelectionStateRows(const FCharacterMaterialEditLeafStructRowArgs& InArgs)
	{
		const TSharedRef<IPropertyHandle>& StateHandle = InArgs.Handle;
		const FStructProperty* StateProperty = CastField<FStructProperty>(StateHandle->GetProperty());
		if (!StateProperty || StateProperty->Struct != FCharacterMaterialEditTextureSelectionState::StaticStruct())
		{
			return false;
		}
		IDetailChildrenBuilder& ChildBuilder = InArgs.ChildBuilder;
		IDetailGroup* ParentGroup = InArgs.ParentGroup;
		const FCharacterMaterialEditParameterDetails::FMakePropertyReset& MakePropertyReset = InArgs.MakePropertyReset;

		const FCharacterMaterialEditTextureSelectionMapping* Mapping = InArgs.Details.FindTextureSelectionMapping(InArgs.Path);
		if (!Mapping)
		{
			// Leave unmapped states on the ordinary path so Show Unmapped retains its warning and row.
			return false;
		}

		const TSharedPtr<IPropertyHandle> SelectionHandle = StateHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, Selection));
		const TSharedPtr<IPropertyHandle> AllowCustomTexturesHandle = StateHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, bAllowCustomTextures));
		const TSharedPtr<IPropertyHandle> UseCustomTexturesHandle = StateHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, bUseCustomTextures));
		const TSharedPtr<IPropertyHandle> CustomTexturesHandle = StateHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionState, CustomTextures));
		if (!SelectionHandle.IsValid() || !SelectionHandle->IsValidHandle()
			|| !AllowCustomTexturesHandle.IsValid() || !AllowCustomTexturesHandle->IsValidHandle()
			|| !UseCustomTexturesHandle.IsValid() || !UseCustomTexturesHandle->IsValidHandle())
		{
			return true;
		}

		const bool bStartExpanded = true;
		IDetailGroup& StateGroup = ParentGroup
			? ParentGroup->AddGroup(StateProperty->GetFName(), StateHandle->GetPropertyDisplayName(), bStartExpanded)
			: ChildBuilder.AddGroup(StateProperty->GetFName(), StateHandle->GetPropertyDisplayName(), bStartExpanded);
		const bool bShowStateChildren = false;
		IDetailPropertyRow& StateRow = StateGroup.HeaderProperty(StateHandle);
		if (MakePropertyReset)
		{
			StateRow.OverrideResetToDefault(MakePropertyReset(StateHandle));
		}
		StateRow.CustomWidget(bShowStateChildren)
			.NameContent()
			[
				StateHandle->CreatePropertyNameWidget()
			];

		IDetailPropertyRow& UseCustomTexturesRow = StateGroup.AddPropertyRow(UseCustomTexturesHandle.ToSharedRef());
		if (MakePropertyReset)
		{
			UseCustomTexturesRow.OverrideResetToDefault(MakePropertyReset(UseCustomTexturesHandle.ToSharedRef()));
		}
		UseCustomTexturesRow.Visibility(TAttribute<EVisibility>::CreateLambda([AllowCustomTexturesHandle]()
		{
			bool bAllowCustomTextures = false;
			return AllowCustomTexturesHandle->GetValue(bAllowCustomTextures) == FPropertyAccess::Success && bAllowCustomTextures
				? EVisibility::Visible
				: EVisibility::Collapsed;
		}));

		TArray<TStrongObjectPtr<UTexture2D>> Thumbnails;
		TArray<int32> Values;
		TArray<FText> Labels;
		Thumbnails.Reserve(Mapping->TextureSelections.Num());
		Values.Reserve(Mapping->TextureSelections.Num());
		Labels.Reserve(Mapping->TextureSelections.Num());
		for (const FCharacterMaterialTextureSelection& TextureSelection : Mapping->TextureSelections)
		{
			Thumbnails.Emplace(TextureSelection.Thumbnail.LoadSynchronous());
			Values.Add(TextureSelection.PropertyValue);
			Labels.Add(TextureSelection.Label.IsEmpty()
				? FText::Format(LOCTEXT("TexturePresetFallback", "Preset {0}"), FText::AsNumber(TextureSelection.PropertyValue))
				: TextureSelection.Label);
		}

		const FText PresetLabel = LOCTEXT("TexturePreset", "Texture Preset");
		IDetailPropertyRow& SelectionRow = StateGroup.AddPropertyRow(SelectionHandle.ToSharedRef());
		SelectionRow.DisplayName(PresetLabel);
		if (MakePropertyReset)
		{
			SelectionRow.OverrideResetToDefault(MakePropertyReset(SelectionHandle.ToSharedRef()));
		}
		const bool bHasPresets = !Mapping->TextureSelections.IsEmpty();
		SelectionRow.Visibility(TAttribute<EVisibility>::CreateLambda([AllowCustomTexturesHandle, UseCustomTexturesHandle, bHasPresets]()
		{
			if (!bHasPresets)
			{
				return EVisibility::Collapsed;
			}

			bool bAllowCustomTextures = false;
			bool bUseCustomTextures = false;
			const bool bIsCustomMode = AllowCustomTexturesHandle->GetValue(bAllowCustomTextures) == FPropertyAccess::Success && bAllowCustomTextures
				&& UseCustomTexturesHandle->GetValue(bUseCustomTextures) == FPropertyAccess::Success && bUseCustomTextures;
			return bIsCustomMode ? EVisibility::Collapsed : EVisibility::Visible;
		}));
		const bool bShowSelectionChildren = false;
		FDetailWidgetRow& SelectionWidgetRow = SelectionRow.CustomWidget(bShowSelectionChildren);
		SelectionWidgetRow.IsEnabled(TAttribute<bool>::CreateLambda([SelectionHandle]()
		{
			return SelectionHandle->IsValidHandle() && SelectionHandle->IsEditable();
		}));
		SelectionWidgetRow
		.NameContent()
		[
			SNew(STextBlock)
			.Text(PresetLabel)
			.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
		]
		.ValueContent()
		.MinDesiredWidth(125.0f)
		[
			SNew(STextureSelectionComboBox, Thumbnails, Labels)
			.SelectedIndex_Lambda([SelectionHandle, Values]()
			{
				int32 Value = 0;
				return SelectionHandle->GetValue(Value) == FPropertyAccess::Success ? Values.IndexOfByKey(Value) : INDEX_NONE;
			})
			.OnSelectionChanged_Lambda([SelectionHandle, Values](int32 Index)
			{
				if (Values.IsValidIndex(Index) && SelectionHandle->IsValidHandle() && SelectionHandle->IsEditable())
				{
					SelectionHandle->SetValue(Values[Index], EPropertyValueSetFlags::DefaultFlags);
				}
			})
		];

		if (CustomTexturesHandle.IsValid() && CustomTexturesHandle->IsValidHandle())
		{
			const TSharedPtr<IPropertyHandleArray> CustomTexturesArray = CustomTexturesHandle->AsArray();
			uint32 NumCustomTextures = 0;
			if (CustomTexturesArray.IsValid()
				&& CustomTexturesArray->GetNumElements(NumCustomTextures) == FPropertyAccess::Success)
			{
				for (uint32 Index = 0; Index < NumCustomTextures; ++Index)
				{
					const TSharedRef<IPropertyHandle> TextureHandle = CustomTexturesArray->GetElement(Index);
					const TSharedPtr<IPropertyHandle> TextureNameHandle = TextureHandle->GetChildHandle(
						GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditCustomTexture, TextureName));
					const TSharedPtr<IPropertyHandle> DefaultTextureHandle = TextureHandle->GetChildHandle(
						GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditCustomTexture, DefaultTexture));
					if (!DefaultTextureHandle.IsValid() || !DefaultTextureHandle->IsValidHandle())
					{
						continue;
					}

					FName TextureName = NAME_None;
					if (!TextureNameHandle.IsValid() || TextureNameHandle->GetValue(TextureName) != FPropertyAccess::Success || TextureName.IsNone())
					{
						TextureName = FName(*FString::Printf(TEXT("CustomTexture_%u"), Index + 1));
					}

					const FText TextureLabel = FText::FromName(TextureName);
					IDetailPropertyRow& TextureRow = StateGroup.AddPropertyRow(DefaultTextureHandle.ToSharedRef());
					if (MakePropertyReset)
					{
						TextureRow.OverrideResetToDefault(MakePropertyReset(DefaultTextureHandle.ToSharedRef()));
					}
					TextureRow.DisplayName(TextureLabel)
						.Visibility(TAttribute<EVisibility>::CreateLambda(
							[AllowCustomTexturesHandle, UseCustomTexturesHandle]()
						{
							bool bAllowCustomTextures = false;
							bool bUseCustomTextures = false;
							return AllowCustomTexturesHandle->GetValue(bAllowCustomTextures) == FPropertyAccess::Success && bAllowCustomTextures
								&& UseCustomTexturesHandle->GetValue(bUseCustomTextures) == FPropertyAccess::Success && bUseCustomTextures
								? EVisibility::Visible
								: EVisibility::Collapsed;
						}));
				}
			}
		}

		return true;
	}
}

FCharacterMaterialEditLeafStructRowRegistry::FCharacterMaterialEditLeafStructRowRegistry()
{
	// Seeded here rather than by the module so that details built before or without module startup (tests) match.
	Register(FCharacterMaterialEditTextureSelectionState::StaticStruct(), &AddTextureSelectionStateRows);
}

FCharacterMaterialEditLeafStructRowRegistry& FCharacterMaterialEditLeafStructRowRegistry::Get()
{
	static FCharacterMaterialEditLeafStructRowRegistry Registry;
	return Registry;
}

void FCharacterMaterialEditLeafStructRowRegistry::Register(TNotNull<const UScriptStruct*> InStruct, FCharacterMaterialEditLeafStructRowBuilder InBuilder)
{
	Builders.Add(InStruct, MoveTemp(InBuilder));
}

void FCharacterMaterialEditLeafStructRowRegistry::Unregister(TNotNull<const UScriptStruct*> InStruct)
{
	Builders.Remove(InStruct);
}

const FCharacterMaterialEditLeafStructRowBuilder* FCharacterMaterialEditLeafStructRowRegistry::Find(const UScriptStruct* InStruct) const
{
	return InStruct ? Builders.Find(InStruct) : nullptr;
}

#undef LOCTEXT_NAMESPACE
