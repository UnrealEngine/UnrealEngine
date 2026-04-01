// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsActorWorldPartitionPinnedQueries.generated.h"

/**
 * Registers queries that keep FWorldPartitionPinnedColumn in sync with the World Partition
 * pinned actor state.
 */
UCLASS()
class UActorWorldPartitionPinnedDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UActorWorldPartitionPinnedDataStorageFactory() override = default;

	void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

private:
	/**
	 * Adds FWorldPartitionPinnedColumn to actor rows that support pinning
	 * and do not already have the column.
	 */
	void RegisterActorAddWorldPartitionPinnedColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;

	/**
	 * Syncs the World Partition pinned state to FWorldPartitionPinnedColumn if they differ.
	 */
	void RegisterActorWorldPartitionPinnedToColumnQuery(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;

	/**
	 * Applies the column's bIsPinned value back to the World Partition via PinActors / UnpinActors if the FTypedElementSyncBackToWorldTag
	 * has been set and the bIsPinned differs.
	 */
	void RegisterWorldPartitionPinnedColumnToActorQuery(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
};
