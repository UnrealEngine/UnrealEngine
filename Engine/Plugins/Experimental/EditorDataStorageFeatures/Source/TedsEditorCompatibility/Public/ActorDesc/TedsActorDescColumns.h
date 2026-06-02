// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "WorldPartition/WorldPartitionHandle.h"

#include "TedsActorDescColumns.generated.h"

/**
 * Tag to identify a row with an unloaded actor
 */
USTRUCT(meta = (DisplayName = "Unloaded Actor"))
struct FEditorDataStorageActorDescTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Column containing the world partition handle for an actor desc in TEDS
 */
USTRUCT(meta = (DisplayName = "World Partition Handle"))
struct FEditorDataStorageWorldPartitionHandleColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	FWorldPartitionHandle Handle;
};

/**
 * Column that stores the World Partition pinned state of a row
 */
USTRUCT(meta = (DisplayName = "World Partition Pinned"))
struct FEditorDataStorageWorldPartitionPinnedColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	bool bIsPinned = false;
};

/**
 * Tag for actor desc rows whose sync is deferred because the handle wasn't ready yet
 * (ex: propagated from a Level Instance show transition before the child desc resolved)
 */
USTRUCT(meta = (DisplayName = "Pending ActorDesc Resync"))
struct FEditorDataStoragePendingActorDescResyncTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

namespace UE::Editor::DataStorage
{
	using FActorDescTag = FEditorDataStorageActorDescTag;
	using FWorldPartitionHandleColumn = FEditorDataStorageWorldPartitionHandleColumn;
	using FWorldPartitionPinnedColumn = FEditorDataStorageWorldPartitionPinnedColumn;
	using FPendingActorDescResyncTag = FEditorDataStoragePendingActorDescResyncTag;
}