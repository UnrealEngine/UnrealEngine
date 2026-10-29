// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelEntityPrefabFactory.h"

#include "EntityPrefab.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelEntity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LevelEntityPrefabFactory)

#define LOCTEXT_NAMESPACE "LevelEntityPrefabFactory"

ULevelEntityPrefabFactory::ULevelEntityPrefabFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UEntityPrefab::StaticClass();
}

bool ULevelEntityPrefabFactory::CanCreateNew() const
{
	return UE::LevelEntityStatics::bAllowLevelEntityPrefabs;
}

FString ULevelEntityPrefabFactory::GetDefaultNewAssetName() const
{
	return TEXT("NewLevelPrefab");
}

UObject* ULevelEntityPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	return CastChecked<UEntityPrefab>(FKismetEditorUtilities::CreateBlueprint(verse::level_entity::StaticClass(), InParent, Name, BPTYPE_Normal));
}

UObject* ULevelEntityPrefabFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return FactoryCreateNew(Class, InParent, Name, Flags, Context, Warn, NAME_None);
}

FText ULevelEntityPrefabFactory::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Level Prefab");
}

#undef LOCTEXT_NAMESPACE
