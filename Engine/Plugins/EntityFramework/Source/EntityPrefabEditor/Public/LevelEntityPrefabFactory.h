// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"

#include "LevelEntityPrefabFactory.generated.h"

#define UE_API ENTITYPREFABEDITOR_API

/**
 * Creates a prefab derived from level_entity: the kind of prefab a level's level_entity can be replaced with.
 * Only offered while LevelEntity.AllowLevelEntityPrefabs is set.
 */
UCLASS(MinimalAPI, HideCategories=Object)
class ULevelEntityPrefabFactory : public UFactory
{
	GENERATED_BODY()

public:
	UE_API ULevelEntityPrefabFactory();

	UE_API virtual FString GetDefaultNewAssetName() const override;
	UE_API virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn, FName CallingContext) override;
	UE_API virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;

	UE_API virtual FText GetDisplayName() const override;
	UE_API virtual bool CanCreateNew() const override;
};

#undef UE_API
