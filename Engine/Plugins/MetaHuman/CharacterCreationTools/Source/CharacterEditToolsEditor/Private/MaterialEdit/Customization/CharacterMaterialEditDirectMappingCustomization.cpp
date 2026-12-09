// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditDirectMappingCustomization.h"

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
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditDirectMappings.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditDirectMappingCustomization"

namespace
{
	/**
	 * Resolves the parameters available to this entry's MaterialParameter combo: the parameters (of the
	 * entry's ParameterType kind) exposed by the materials of its TargetMaterialSlots. The entry struct is
	 * read directly from the handle's value data. Empty when unresolved or when multiple values are selected.
	 */
	static TArray<FName> ResolveParameterNames(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		void* RawData = nullptr;
		if (InStructHandle->GetValueData(RawData) != FPropertyAccess::Success || !RawData)
		{
			return TArray<FName>();
		}
		const FCharacterMaterialEditDirectMapping& Mapping = *static_cast<const FCharacterMaterialEditDirectMapping*>(RawData);

		TArray<UObject*> OuterObjects;
		InStructHandle->GetOuterObjects(OuterObjects);
		const UCharacterMaterialEditConfigSet* ConfigSet =
			(OuterObjects.Num() > 0 && OuterObjects[0]) ? OuterObjects[0]->GetTypedOuter<UCharacterMaterialEditConfigSet>() : nullptr;
		if (!ConfigSet)
		{
			return TArray<FName>();
		}

		return UE::Character::Private::ResolveSlotMaterialParameterNames(ConfigSet, Mapping.TargetMaterialSlots, Mapping.ParameterType);
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialEditDirectMappingCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditDirectMappingCustomization>();
}

void FCharacterMaterialEditDirectMappingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const TSharedPtr<IPropertyHandle> PropertyNameHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditDirectMapping, PropertyName));
	const TSharedPtr<IPropertyHandle> MaterialParameterHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditDirectMapping, MaterialParameter));

	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		// Summarize the collapsed element as "Property -> Parameter".
		SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		.Text_Lambda([PropertyNameHandle, MaterialParameterHandle]()
		{
			FName PropertyName;
			if (PropertyNameHandle.IsValid())
			{
				PropertyNameHandle->GetValue(PropertyName);
			}
			return FText::Format(
				LOCTEXT("MappingSummary", "{0} -> {1}"),
				PropertyName.IsNone() ? UE::Character::Private::GetNoneText() : FText::FromName(PropertyName),
				UE::Character::Private::GetNameValueText(MaterialParameterHandle));
		})
	];
}

void FCharacterMaterialEditDirectMappingCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	static const FName MaterialParameterName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditDirectMapping, MaterialParameter);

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
		if (!ChildProperty || ChildProperty->GetFName() != MaterialParameterName)
		{
			// PropertyName (its own GetOptions), ParameterType, and TargetMaterialSlots (its own type
			// customization) all keep their default rows.
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		const TSharedRef<IPropertyHandle> MaterialParameterHandle = ChildHandle.ToSharedRef();
		ChildBuilder.AddProperty(MaterialParameterHandle)
			.CustomWidget()
			.NameContent()
			[
				MaterialParameterHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(125.0f)
			[
				SNew(SComboButton)
				.OnGetMenuContent_Lambda([InStructPropertyHandle, MaterialParameterHandle]()
				{
					// Resolve the parameters fresh each time the menu opens, so editing TargetMaterialSlots is
					// reflected without needing the panel to rebuild.
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					for (const FName& ParameterName : ResolveParameterNames(InStructPropertyHandle))
					{
						MenuBuilder.AddMenuEntry(
							FText::FromName(ParameterName),
							FText::GetEmpty(),
							FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([MaterialParameterHandle, ParameterName]()
							{
								MaterialParameterHandle->SetValue(ParameterName);
							})));
					}
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text_Lambda([MaterialParameterHandle]()
					{
						return UE::Character::Private::GetNameValueText(MaterialParameterHandle);
					})
				]
			];
	}
}

#undef LOCTEXT_NAMESPACE
