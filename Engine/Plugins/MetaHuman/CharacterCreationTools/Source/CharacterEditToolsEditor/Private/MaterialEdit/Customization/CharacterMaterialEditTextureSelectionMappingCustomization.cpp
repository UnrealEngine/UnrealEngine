// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEdit/Customization/CharacterMaterialEditTextureSelectionMappingCustomization.h"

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
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"

// CharacterEditToolsEditor
#include "MaterialEdit/Customization/CharacterMaterialEditCustomizationUtils.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditTextureSelectionMappingCustomization"

namespace
{
	/**
	 * Resolves the texture parameters available to this entry's MaterialParameterNames combos: the texture
	 * parameters exposed by the materials of its TargetMaterialSlots. The entry struct is read from the
	 * handle's value data. Empty when unresolved or when multiple values are selected.
	 */
	static TArray<FName> ResolveTextureParameterNames(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		void* RawData = nullptr;
		if (InStructHandle->GetValueData(RawData) != FPropertyAccess::Success || !RawData)
		{
			return TArray<FName>();
		}
		const FCharacterMaterialEditTextureSelectionMapping& Mapping = *static_cast<const FCharacterMaterialEditTextureSelectionMapping*>(RawData);

		TArray<UObject*> OuterObjects;
		InStructHandle->GetOuterObjects(OuterObjects);
		const UCharacterMaterialEditConfigSet* ConfigSet =
			(OuterObjects.Num() > 0 && OuterObjects[0]) ? OuterObjects[0]->GetTypedOuter<UCharacterMaterialEditConfigSet>() : nullptr;
		if (!ConfigSet)
		{
			return TArray<FName>();
		}

		// A texture-selection mapping always writes texture parameters.
		return UE::Character::Private::ResolveSlotMaterialParameterNames(ConfigSet, Mapping.TargetMaterialSlots, ECharacterMaterialEditParameterType::Texture);
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialEditTextureSelectionMappingCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditTextureSelectionMappingCustomization>();
}

void FCharacterMaterialEditTextureSelectionMappingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const TSharedPtr<IPropertyHandle> PropertyNameHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, PropertyName));

	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		// Summarize the collapsed element with its source property name.
		SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		.Text_Lambda([PropertyNameHandle]() { return UE::Character::Private::GetNameValueText(PropertyNameHandle); })
	];
}

void FCharacterMaterialEditTextureSelectionMappingCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const FName ParameterNamesName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, MaterialParameterNames);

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
		if (!ChildProperty || ChildProperty->GetFName() != ParameterNamesName)
		{
			// PropertyName (its own GetOptions), TextureSelections, and TargetMaterialSlots (its own type
			// customization) all keep their default rows.
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		// Render the MaterialParameterNames array with each element scoped to this entry's TargetMaterialSlots'
		// texture parameters. FDetailArrayBuilder reproduces the array's add/remove/reorder header and calls
		// the generator once per element, so editing TargetMaterialSlots is reflected when a combo reopens.
		const TSharedRef<FDetailArrayBuilder> ArrayBuilder = MakeShared<FDetailArrayBuilder>(ChildHandle.ToSharedRef());
		ArrayBuilder->OnGenerateArrayElementWidget(FOnGenerateArrayElementWidget::CreateLambda(
			[InStructPropertyHandle](TSharedRef<IPropertyHandle> ElementHandle, int32 ElementIndex, IDetailChildrenBuilder& ElementBuilder)
			{
				ElementBuilder.AddProperty(ElementHandle)
					.CustomWidget()
					.NameContent()
					[
						ElementHandle->CreatePropertyNameWidget()
					]
					.ValueContent()
					.MinDesiredWidth(125.0f)
					[
						SNew(SComboButton)
						.OnGetMenuContent_Lambda([InStructPropertyHandle, ElementHandle]()
						{
							// Resolve the texture parameters fresh each time the menu opens.
							FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
							for (const FName& ParameterName : ResolveTextureParameterNames(InStructPropertyHandle))
							{
								MenuBuilder.AddMenuEntry(
									FText::FromName(ParameterName),
									FText::GetEmpty(),
									FSlateIcon(),
									FUIAction(FExecuteAction::CreateLambda([ElementHandle, ParameterName]()
									{
										ElementHandle->SetValue(ParameterName);
									})));
							}
							return MenuBuilder.MakeWidget();
						})
						.ButtonContent()
						[
							SNew(STextBlock)
							.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
							.Text_Lambda([ElementHandle]() { return UE::Character::Private::GetNameValueText(ElementHandle); })
						]
					];
			}));

		ChildBuilder.AddCustomBuilder(ArrayBuilder);
	}
}

#undef LOCTEXT_NAMESPACE
