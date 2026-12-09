// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditConfigCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialEditConfigCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditConfigCustomization>();
}

void FCharacterMaterialEditConfigCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle,
	FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		PropertyHandle->CreatePropertyValueWidget()
	];
}

void FCharacterMaterialEditConfigCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle,
	IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	UObject* Object = nullptr;
	if (PropertyHandle->GetValue(Object) != FPropertyAccess::Success || !IsValid(Cast<UCharacterMaterialEditConfig>(Object)))
	{
		return;
	}

	// The immediate child is an object wrapper carrying the same property, not a config field.
	// Adding that wrapper as a property re-enters this customization and hides the actual fields.
	// External rows also keep hierarchy lookup paths relative to the config, not the enclosing Configs map.
	const TArray<UObject*> Objects{ Object };
	ChildBuilder.AddExternalObjectProperty(Objects, GET_MEMBER_NAME_CHECKED(UCharacterMaterialEditConfig, CustomPropertiesStruct));
	ChildBuilder.AddExternalObjectProperty(Objects, GET_MEMBER_NAME_CHECKED(UCharacterMaterialEditConfig, Mappings));
}
