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

namespace UE::Editor::DataStorage
{
	using FActorDescTag = FEditorDataStorageActorDescTag;
	using FWorldPartitionHandleColumn = FEditorDataStorageWorldPartitionHandleColumn;
}