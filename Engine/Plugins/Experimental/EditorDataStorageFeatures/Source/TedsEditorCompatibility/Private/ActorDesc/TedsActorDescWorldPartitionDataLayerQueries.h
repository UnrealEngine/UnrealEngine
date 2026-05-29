// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsActorDescWorldPartitionDataLayerQueries.generated.h"

/**
 * Registers queries to sync FWorldPartitionDataLayerColumn for unloaded actors.
 */
UCLASS()
class UActorDescWorldPartitionDataLayerDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UActorDescWorldPartitionDataLayerDataStorageFactory() override = default;

	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
