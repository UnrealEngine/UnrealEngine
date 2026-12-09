// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/CharacterMaterialEditPropertyBagSchema.h"

#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditPropertyBagSchema)

namespace UE::CharacterMaterialEdit::Private
{
	void SetHierarchyTransactional(TNotNull<UHierarchyElement*> Element)
	{
		Element->SetFlags(RF_Transactional);
		for (UHierarchyElement* Child : Element->GetChildren())
		{
			SetHierarchyTransactional(Child);
		}
	}
}

UPropertyBagHierarchyRoot* UCharacterMaterialEditPropertyBagSchema::GetHierarchyRoot(const TArray<UObject*>& ObjectsWithProperty) const
{
	if (ObjectsWithProperty.Num() != 1)
	{
		return nullptr;
	}
	const UCharacterMaterialEditConfig* Config = Cast<UCharacterMaterialEditConfig>(ObjectsWithProperty[0]);
	return Config ? Cast<UPropertyBagHierarchyRoot>(Config->PropertyHierarchy) : nullptr;
}

void UCharacterMaterialEditPropertyBagSchema::InitializeHierarchy(TNotNull<UCharacterMaterialEditConfig*> Config) const
{
	if (Config->IsTemplate() || Config->HasAnyFlags(RF_NeedLoad) || Config->PropertyHierarchy)
	{
		return;
	}

	UPropertyBagHierarchyRoot* Root = NewObject<UPropertyBagHierarchyRoot>(Config, NAME_None, RF_Transactional);
	Config->PropertyHierarchy = Root;
	if (Config->CustomPropertiesStruct.IsValid())
	{
		// Import only into a new root: the engine helper appends without deduplicating properties.
		TransferPropertyBagMetadataIntoHierarchy(Config->CustomPropertiesStruct, *Root);
	}
	UE::CharacterMaterialEdit::Private::SetHierarchyTransactional(Root);
}
