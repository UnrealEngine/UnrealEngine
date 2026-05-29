// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsActorDescWorldPartitionSubPackageQueries.generated.h"

/**
 * Registers queries to sync FWorldPartitionSubPackageColumn for unloaded actors.
 */
UCLASS()
class UActorDescWorldPartitionSubPackageDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UActorDescWorldPartitionSubPackageDataStorageFactory() override = default;

	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
