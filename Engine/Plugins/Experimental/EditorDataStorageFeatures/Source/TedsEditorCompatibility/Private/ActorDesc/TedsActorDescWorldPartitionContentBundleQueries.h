// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsActorDescWorldPartitionContentBundleQueries.generated.h"

/**
 * Registers queries to sync FWorldPartitionContentBundleColumn for unloaded actors.
 */
UCLASS()
class UActorDescWorldPartitionContentBundleDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UActorDescWorldPartitionContentBundleDataStorageFactory() override = default;

	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
