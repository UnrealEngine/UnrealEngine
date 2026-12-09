// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Factories/Factory.h"

#include "EntityPrefabWithTransformComponentFactory.generated.h"

#define UE_API ENTITYPREFABEDITOR_API

namespace verse
{
	class entity;
}

UCLASS(MinimalAPI, HideCategories=Object)
class UEntityPrefabWithTransformComponentFactory : public UFactory
{
	GENERATED_BODY()

public:
	UE_API UEntityPrefabWithTransformComponentFactory();

	// UFactory Interface
	UE_API virtual FString GetDefaultNewAssetName() const override;
	UE_API virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn, FName CallingContext) override;
	UE_API virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	
	UE_API virtual FText GetDisplayName() const override;

private:

	// UObject Interface
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	virtual bool ConfigureProperties() override;

	/** The parent entity class selected by the user, or nullptr for an empty prefab. */
	TSubclassOf<verse::entity> ParentEntityClass;

};

#undef UE_API
