// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabFactory.h"

#include "AssetTypeCategories.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "TransformEntityComponent.h"
#include "Kismet2/KismetEditorUtilities.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabFactory)

#define LOCTEXT_NAMESPACE "EntityPrefabFactory"

UEntityPrefabFactory::UEntityPrefabFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UEntityPrefab::StaticClass();
}

FString UEntityPrefabFactory::GetDefaultNewAssetName() const
{
	return TEXT("NewEmptyPrefab");
}

UObject* UEntityPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	UEntityPrefab* EntityPrefab = CastChecked<UEntityPrefab>(FKismetEditorUtilities::CreateBlueprint(verse::entity::StaticClass(), InParent, Name, BPTYPE_Normal));
	return EntityPrefab;
}

UObject* UEntityPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return FactoryCreateNew(Class, InParent, Name, Flags, Context, Warn, NAME_None);
}

FText UEntityPrefabFactory::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Empty Entity Prefab");
}

uint32 UEntityPrefabFactory::GetMenuCategories() const
{
	// No flags because this should not show up by default for users. The Entity-Prefab-With-Transform-Component-Factory should be used instead.
	return EAssetTypeCategories::None;
}

#undef LOCTEXT_NAMESPACE
