// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Factories/Factory.h"

#include "LevelEntityPrefabFactory.generated.h"

#define UE_API ENTITYPREFABEDITOR_API

namespace verse
{
	class level_entity;
}

/**
 * Creates a prefab derived from level_entity: the kind of prefab a level's level_entity can be replaced with.
 * When level prefabs exist, the user may pick one of them as the new prefab's parent instead.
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

private:
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	virtual bool ConfigureProperties() override;

	/** The level prefab picked as the new prefab's parent, or null for level_entity itself. */
	TSubclassOf<verse::level_entity> ParentLevelPrefabClass;
};

#undef UE_API
