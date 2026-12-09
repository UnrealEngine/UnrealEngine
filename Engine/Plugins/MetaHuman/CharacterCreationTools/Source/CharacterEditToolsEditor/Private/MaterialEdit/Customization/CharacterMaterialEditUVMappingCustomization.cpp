// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditUVMappingCustomization.h"

// CoreUObject
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

// SlateCore
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"

// Slate
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

// PropertyEditor
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"

// CharacterEditToolsEditor
#include "MaterialEdit/Customization/CharacterMaterialEditCustomizationUtils.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditUVMappingCustomization"

namespace 
{
	/**
	 * Resolves the scalar parameters available to this UV entry's ParameterU / ParameterV combos: the scalar
	 * parameters of the materials of the entry's TargetMaterialSlots. Empty when unresolved or when multiple
	 * values are selected.
	 */
	static TArray<FName> ResolveUVParameterNames(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		void* RawData = nullptr;
		if (InStructHandle->GetValueData(RawData) != FPropertyAccess::Success || !RawData)
		{
			return TArray<FName>();
		}
		const FCharacterMaterialEditUVMapping& UVMapping = *static_cast<const FCharacterMaterialEditUVMapping*>(RawData);

		TArray<UObject*> OuterObjects;
		InStructHandle->GetOuterObjects(OuterObjects);
		const UCharacterMaterialEditConfigSet* ConfigSet =
			(OuterObjects.Num() > 0 && OuterObjects[0]) ? OuterObjects[0]->GetTypedOuter<UCharacterMaterialEditConfigSet>() : nullptr;
		if (!ConfigSet)
		{
			return TArray<FName>();
		}

		// U and V are scalar coordinates, so only scalar parameters are relevant.
		return UE::Character::Private::ResolveSlotMaterialParameterNames(ConfigSet, UVMapping.TargetMaterialSlots, ECharacterMaterialEditParameterType::Scalar);
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialEditUVMappingCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditUVMappingCustomization>();
}

void FCharacterMaterialEditUVMappingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const TSharedPtr<IPropertyHandle> LabelHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditUVMapping, Label));
	const TSharedPtr<IPropertyHandle> PropertyUHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditUVMapping, PropertyU));
	const TSharedPtr<IPropertyHandle> PropertyVHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditUVMapping, PropertyV));

	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		// Summarize the collapsed element with its Label, falling back to its U / V source properties.
		SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		.Text_Lambda([LabelHandle, PropertyUHandle, PropertyVHandle]()
		{
			FText Label;
			if (LabelHandle.IsValid())
			{
				LabelHandle->GetValue(Label);
			}
			if (!Label.IsEmpty())
			{
				return Label;
			}
			return FText::Format(
				LOCTEXT("UVMappingSummary", "{0} / {1}"),
				UE::Character::Private::GetNameValueText(PropertyUHandle),
				UE::Character::Private::GetNameValueText(PropertyVHandle));
		})
	];
}

void FCharacterMaterialEditUVMappingCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const FName ParameterUName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditUVMapping, ParameterU);
	const FName ParameterVName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditUVMapping, ParameterV);

	uint32 NumChildren = 0;
	InStructPropertyHandle->GetNumChildren(NumChildren);
	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = InStructPropertyHandle->GetChildHandle(ChildIndex);
		if (!ChildHandle.IsValid())
		{
			continue;
		}

		const FProperty* ChildProperty = ChildHandle->GetProperty();
		const bool bIsParameterRow = ChildProperty && (ChildProperty->GetFName() == ParameterUName || ChildProperty->GetFName() == ParameterVName);
		if (!bIsParameterRow)
		{
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		const TSharedRef<IPropertyHandle> ParameterHandle = ChildHandle.ToSharedRef();
		ChildBuilder.AddProperty(ParameterHandle)
			.CustomWidget()
			.NameContent()
			[
				ParameterHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(125.0f)
			[
				SNew(SComboButton)
				.OnGetMenuContent_Lambda([InStructPropertyHandle, ParameterHandle]()
				{
					// Resolve the scalar parameters fresh each time the menu opens, so editing
					// TargetMaterialSlots is reflected without needing the panel to rebuild.
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					for (const FName& ParameterName : ResolveUVParameterNames(InStructPropertyHandle))
					{
						MenuBuilder.AddMenuEntry(
							FText::FromName(ParameterName),
							FText::GetEmpty(),
							FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([ParameterHandle, ParameterName]()
							{
								ParameterHandle->SetValue(ParameterName);
							})));
					}
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text_Lambda([ParameterHandle]()
					{
						return UE::Character::Private::GetNameValueText(ParameterHandle);
					})
				]
			];
	}
}

#undef LOCTEXT_NAMESPACE
