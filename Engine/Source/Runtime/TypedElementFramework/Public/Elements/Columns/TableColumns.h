// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "UObject/ObjectMacros.h"

#include "TableColumns.generated.h"

/** The handle of the table a row describes. */
USTRUCT(meta = (DisplayName = "Table handle"))
struct FEditorDataStorageTableHandleColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsTableHandle Table;
};

/** The kind of table a row describes. */
USTRUCT(meta = (DisplayName = "Table type"))
struct FEditorDataStorageTableTypeColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Sortable))
	EEditorDataStorageTableType Type = EEditorDataStorageTableType::Invalid;
};

/**
 * The number of tables that have the described table as their source. Derivatives are declared by users from this table as a
 * template, while variants are generated when rows change their column composition, so a high variant count means the table's
 * rows frequently gain or lose columns.
 */
USTRUCT(meta = (DisplayName = "Child count"))
struct FEditorDataStorageTableChildCountColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Number of dynamically generated variants of the described table. */
	UPROPERTY(meta = (Sortable, DisplayName = "Variants"))
	int32 VariantCount = 0;

	/** Number of tables declared with the described table as their template. */
	UPROPERTY(meta = (Sortable, DisplayName = "Derivatives"))
	int32 DerivativeCount = 0;
};

/** The number of columns, including tags, in the described table's composition. */
USTRUCT(meta = (DisplayName = "Column count"))
struct FEditorDataStorageTableColumnCountColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Sortable))
	int32 ColumnCount = 0;
};

/**
 * The number of rows the described table holds, now and at its highest. A peak well above the current count means the table once
 * needed far more room than it uses today. Refreshed every frame while tables are being mirrored. Only available in Debug and
 * Development builds and stays zero in Shipping and Test builds, including shipping editor builds.
 */
USTRUCT(meta = (DisplayName = "Row count"))
struct FEditorDataStorageTableRowCountColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Number of rows the described table currently holds. */
	UPROPERTY(meta = (Sortable, DisplayName = "Current"))
	int32 RowCount = 0;

	/** Highest number of rows the described table has held at once. */
	UPROPERTY(meta = (Sortable, DisplayName = "Peak"))
	int32 PeakRowCount = 0;
};

/**
 * How the described table divides its storage into chunks. Both values are fixed when the table is created, so they say what the
 * table was configured to do rather than what it currently costs. Only available in Debug and Development builds and stays zero in
 * Shipping and Test builds, including shipping editor builds.
 */
USTRUCT(meta = (DisplayName = "Chunk config"))
struct FEditorDataStorageTableChunkConfigColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Size in bytes of a single chunk. */
	UPROPERTY(meta = (Sortable, DisplayName = "Bytes/Chunk"))
	int32 ChunkMemorySize = 0;

	/** Number of rows that fit in a single chunk. */
	UPROPERTY(meta = (Sortable, DisplayName = "Rows/Chunk"))
	int32 RowsPerChunk = 0;
};

/**
 * The number of chunks the described table tracks, now and at its highest. A peak well above the current count means the table once
 * needed far more chunks than it uses today. Refreshed every frame while tables are being mirrored. Only available in Debug and
 * Development builds and stays zero in Shipping and Test builds, including shipping editor builds.
 */
USTRUCT(meta = (DisplayName = "Chunk count"))
struct FEditorDataStorageTableChunkCountColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Number of chunks the table tracks, including any that have released their buffer again. */
	UPROPERTY(meta = (Sortable, DisplayName = "Current"))
	int32 ChunkCount = 0;

	/** Highest number of chunks the table has tracked at once. */
	UPROPERTY(meta = (Sortable, DisplayName = "Peak"))
	int32 PeakChunkCount = 0;

	/** Number of chunks holding a buffer, so the ones that cost memory. */
	UPROPERTY()
	int32 AllocatedChunkCount = 0;
};

/**
 * The number of times every row left the described table at once. A high count means rows keep cycling through the table.
 * Refreshed every frame while tables are being mirrored. Only available in Debug and Development builds and stays zero in Shipping
 * and Test builds, including shipping editor builds.
 */
USTRUCT(meta = (DisplayName = "Drain count"))
struct FEditorDataStorageTableDrainCountColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Sortable))
	int32 DrainCount = 0;
};

/**
 * The memory the described table occupies and how tightly its rows are packed into it. A large total with a low fill means the
 * table is paying for chunk space no row uses, which is what tuning its chunk size recovers. Refreshed every frame while table
 * memory is being tracked. Only available in Debug and Development builds and stays zero in Shipping and Test builds, including
 * shipping editor builds.
 */
USTRUCT(meta = (DisplayName = "Memory"))
struct FEditorDataStorageTableMemoryColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Total memory held by the table, being the chunks it has allocated plus its own bookkeeping. */
	UPROPERTY(meta = (Sortable, DisplayName = "Size"))
	int64 TotalSize = 0;

	/** The share of the chunk memory that holds rows, from 0 to 1. */
	UPROPERTY(meta = (Sortable, DisplayName = "Fill"))
	float Occupancy = 0.0f;

	/** Memory held by the allocated chunks, so the part of TotalSize that Occupancy is measured against. */
	UPROPERTY()
	int64 ChunkMemoryTotal = 0;

	/** Chunk memory that no row occupies. */
	UPROPERTY()
	int64 WastedSize = 0;

	/**
	 * What the table spends on managing its rows rather than on storing them, so everything in TotalSize that is not chunk
	 * memory. This is all an empty table costs, and it grows with the number of columns in the table.
	 */
	UPROPERTY()
	int64 OverheadSize = 0;
};

namespace UE::Editor::DataStorage
{
	using FTableHandleColumn = FEditorDataStorageTableHandleColumn;
	using FTableTypeColumn = FEditorDataStorageTableTypeColumn;
	using FTableChildCountColumn = FEditorDataStorageTableChildCountColumn;
	using FTableColumnCountColumn = FEditorDataStorageTableColumnCountColumn;
	using FTableRowCountColumn = FEditorDataStorageTableRowCountColumn;
	using FTableChunkConfigColumn = FEditorDataStorageTableChunkConfigColumn;
	using FTableChunkCountColumn = FEditorDataStorageTableChunkCountColumn;
	using FTableDrainCountColumn = FEditorDataStorageTableDrainCountColumn;
	using FTableMemoryColumn = FEditorDataStorageTableMemoryColumn;

	/** The hierarchy that places the row describing a table under the row of the table it was derived from. */
	inline const FName TableInfoHierarchyName("Editor_TableInfoHierarchy");
	/**
	 * The statistics group that table and row counts are published under. It belongs to the data storage, which removes the whole
	 * group once no debug option needs it, so other systems shouldn't publish under it.
	 */
	inline const FName TableStatsGroupName("Tables");
} // namespace UE::Editor::DataStorage
