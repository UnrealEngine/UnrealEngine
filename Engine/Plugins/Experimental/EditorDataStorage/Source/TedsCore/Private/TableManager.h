// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <atomic>

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Delegates/IDelegateInstance.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementQueryFunctions.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Mass/ArchetypeTypes.h"
#include "Misc/Timespan.h"
#include "UObject/NameTypes.h"

#include "TableManager.generated.h"

struct FMassArchetypeCompositionDescriptor;
struct FMassEntityManager;
class UScriptStruct;

/**
 * Base type for the tag that automatically gets added to any table to identify it.
 * This is used to check if a table is exactly the expected table.
 */
USTRUCT(meta = (DisplayName = "Table Id", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataStorageTableIdDynamicTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Base type for the tag that automatically gets added to any table to identify itself and derived tables.
 * This is used to check if a table is a kind of the expected table.
 */
USTRUCT(meta = (DisplayName = "Table Derivative", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataStorageTableDerivativeDynamicTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

namespace UE::Editor::DataStorage
{
	using FTableIdDynamicTag = FEditorDataStorageTableIdDynamicTag;
	using FTableDerivativeDynamicTag = FEditorDataStorageTableDerivativeDynamicTag;

	class FDynamicColumnGenerator;
	class ICoreProvider;

	class FTableManager final
	{
	public:
		FTableManager(ICoreProvider& InDataStorage, FMassEntityManager& InMassEntityManager, FDynamicColumnGenerator& InDynamicColumns);
		~FTableManager();

		void Clear();

		/**
		 * Passing true enables table mirroring and passing false releases an earlier enable. Mirroring stays on until every enable has
		 * been released. While on, information about every table is mirrored into rows so tables can be inspected through TEDS itself.
		 * The change is applied by the next call to UpdateTableInfoRows.
		 */
		void EnableTableMirroring(bool bEnabled);
		bool IsTableMirroringEnabled() const;
		/**
		 * Passing true enables table memory tracking and passing false releases an earlier enable. Tracking stays on until every enable
		 * has been released. While on, the memory used by the tables is reported. The change is applied by the next call to
		 * UpdateTableInfoRows.
		 */
		void EnableTableMemoryTracking(bool bEnabled);
		bool IsTableMemoryTrackingEnabled() const;
		/**
		 * Applies changes to the enabled options and writes the info rows of new and changed tables. Stops writing rows once the
		 * allowance runs out and leaves the remaining tables for the next call.
		 */
		void UpdateTableInfoRows(FTimespan TimeAllowance);

		TableHandle Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName);
		TableHandle Register(
			TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName, FTableRegistrationOptions Options);
		/** Registers a table with the tags of the listed relations added to its composition. */
		TableHandle Register(TConstArrayView<const UScriptStruct*> ColumnList,
			TConstArrayView<Queries::TRelation<Queries::ERelationMatch::IsIn>> Relations, const FName& TableName,
			FTableRegistrationOptions Options);
		/**
		 * Registers a table using caller provided identity tags instead of generating a pair. The tags are added to the
		 * composition, so the archetype matches what an external system creating the same rows would produce and those
		 * rows land in this table rather than in a separate archetype. The type has to be provided as it can't be
		 * inferred from the source table.
		 *
		 * Note: the generated tags used by the other overloads guarantee that every table has a unique composition, and
		 * therefore its own archetype. Supplying the tags gives that guarantee up. Two tables registered with the same
		 * columns and the same tags resolve to a single archetype, and since the archetype is what maps back to a table
		 * only the most recently registered one will be found for a row. Callers are responsible for keeping the tags
		 * unique per table.
		 */
		TableHandle Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName,
			FTableRegistrationOptions Options, ETableType Type, TNonNullPtr<const UScriptStruct> IdTag,
			TNonNullPtr<const UScriptStruct> DerivativeTag);
		
		bool IsTableValid(TableHandle Table) const;

		TableHandle Find(const FName& TableName) const;
		TableHandle Find(const FMassArchetypeHandle& Archetype) const;
		TableHandle Find(RowHandle Row) const;
		
		void List(TFunctionRef<void(TableHandle)> Callback) const;
		void List(ETableType TableType, TFunctionRef<void(TableHandle)> Callback) const;
		
		void ListColumns(TableHandle Table, TFunctionRef<bool(const UScriptStruct*)> Callback) const;
		bool HasColumns(TableHandle Table, TConstArrayView<const UScriptStruct*> Columns) const;
		
		FTableInfoView GetInfo(TableHandle Table) const;
		void ListRows(TableHandle Table, TFunctionRef<void(FRowHandleArrayView)> Callback) const;
		/**
		 * Removes every row in the table and its variants. The table itself stays registered. Passing a variant clears the table it
		 * was generated from as a whole. Relation tables aren't supported.
		 */
		void RemoveAllRows(TableHandle Table);

		void RegisterForeignKey(TableHandle Table, const FName& Domain, Queries::TConstQueryFunction<FForeignKey> KeyConstructor);
		Queries::EFlowControl BuildForeignKeys(TArrayView<FForeignKey> Results, const FName& Domain,
			Queries::TForwardingConstQueryContext<Queries::CurrentTableInfo> Contract, Queries::IQueryFunctionResponse& Response) const;
		void ListForeignKeyDomains(TableHandle Table, bool bIncludeSources, TFunctionRef<void(const FName&)> Callback) const;

		FMassArchetypeHandle GetArchetype(TableHandle Table) const;

		/**
		 * Heap memory held to keep track of the tables. Excludes the Mass archetypes backing them and anything captured by a
		 * foreign key constructor. Only up to date while table memory is tracked, and refreshed by UpdateStats.
		 */
		SIZE_T GetAllocatedSize() const;
	private:
		struct FTableInfo
		{
			using ForeignKeyMap = TMap<FName, Queries::TConstQueryFunction<FForeignKey>>;
			ForeignKeyMap ForeignKeyConstructors;
			TArray<TableHandle> Variants;
			TArray<TableHandle> Derivatives;
			FMassArchetypeHandle Archetype;
			FName Name;
			ETableType Type;
			// The tag that's unique to this table and its variants.
			TNonNullPtr<const UScriptStruct> IdTag;
			// The tag that identifies this table, its variants and all its derivatives.
			// Relation tables are the exception: they carry only their own relation tag, so IdTag and DerivativeTag are both set to it.
			TNonNullPtr<const UScriptStruct> DerivativeTag;
			// If this is a dynamically generated variant then the Source represents the table used as the basis for the variant.
			// If this is a derived copy then the Source represents the table that was passed in as the template for this table.
			TableHandle Source;
			// The row describing this table while tables are mirrored or their memory is tracked. Invalid at all other times. The info
			// rows belong to this manager, and changing them from outside of it isn't supported.
			RowHandle InfoRow = InvalidRowHandle;
		};

		/**
		 * The rows holding the statistics published about the tables. The group is valid while tables are mirrored or their memory is
		 * tracked, the count statistics while tables are mirrored and the memory statistics while their memory is tracked.
		 */
		struct FStatRows
		{
			// One entry per ETableType, with the Invalid slot left unused so a type indexes the array directly.
			static constexpr int32 TableTypeCount = static_cast<int32>(ETableType::Relation) + 1;

			// Root the statistics hang off, and what a lookup in the StatsGroup mapping domain resolves to.
			RowHandle Group = InvalidRowHandle;
			RowHandle TableCount = InvalidRowHandle;
			RowHandle RowCount = InvalidRowHandle;
			RowHandle AssignedRowCount = InvalidRowHandle;
			RowHandle ReservedRowCount = InvalidRowHandle;
			// Zero initialized rather than assigned, as an invalid row handle is zero.
			RowHandle TableCountPerType[TableTypeCount] = {};
			RowHandle Memory = InvalidRowHandle;
			RowHandle RowMemory = InvalidRowHandle;
			RowHandle UnusedChunkMemory = InvalidRowHandle;
			RowHandle MassBookkeepingMemory = InvalidRowHandle;
			RowHandle TedsBookkeepingMemory = InvalidRowHandle;
			RowHandle RowHandleMemory = InvalidRowHandle;
			RowHandle AssignedRowHandleMemory = InvalidRowHandle;
			RowHandle ReservedRowHandleMemory = InvalidRowHandle;
			RowHandle FreeRowHandleMemory = InvalidRowHandle;
			RowHandle RowHandleBookkeepingMemory = InvalidRowHandle;
		};

		/** The steps UpdateStats cycles through, in the order they run. */
		enum class EStatsStep : uint8
		{
			ForgetRemovedStats,
			Group,
			CountStats,
			MemoryStats,
			TableCounts,
			TedsBookkeepingMemory,
			Count
		};

		bool HasTableInfoRows() const;
		/**
		 * Removes the rows describing the tables and queues them to be created again with the columns for the options that are
		 * enabled. Rows can be left in a hierarchy, so starting over is simpler than taking columns and relations away from rows
		 * that stay.
		 */
		void RebuildTableInfoRows();
		void CreateTableInfoRows();
		void RemoveTableInfoRows();

		void OnNewArchetype(const FMassArchetypeHandle& Archetype);

		/** Returns the table the info rows are stored in for the provided options. */
		TableHandle GetOrCreateTableInfoTable(bool bMirrorTables, bool bTrackTableMemory);
		FHierarchyHandle GetOrCreateTableInfoHierarchy();
		void WriteTableInfoRow(TableHandle Table);
		void WriteTableMirrorColumns(TableHandle Table, RowHandle Row);
		/**
		 * Starts the processor that keeps the mirrored counts without an event to write them through on, such as the number of rows
		 * a table holds, up to date.
		 */
		void RegisterCountSyncQuery();
		/** Starts the processor that keeps the memory used by every table up to date. */
		void RegisterMemorySyncQuery();
		void UnregisterSyncQueries();
		/** Adds the root of the group the statistics hang off. */
		void CreateStatGroup();
		void RemoveStats();
		/** Adds the count statistics to the group, leaving their values to be written separately. */
		void CreateCountStats();
		void RemoveCountStats();
		/** Adds the memory statistics to the group, leaving their values to be written separately. */
		void CreateMemoryStats();
		void RemoveMemoryStats();
		/**
		 * Removes the statistics of every set that lost a row to something other than this manager, so UpdateStats creates the set
		 * again instead of writing to rows that are gone.
		 */
		void ForgetRemovedStats();
		/**
		 * Brings the statistics published about the tables in line with the tables that are registered and the options that are
		 * enabled, creating and removing statistics as the options change. The work is split into steps, run until the allowance
		 * runs out and resumed by the next call. The values that change every frame are written by WriteSyncedStats instead.
		 */
		void UpdateStats(FTimespan TimeAllowance);
		void RunStatsStep(EStatsStep Step);
		/**
		 * Writes the statistics that change every frame. The row counts and the row handle memory come from one read of the entity
		 * storage, with the split into assigned and reserved rows summed over the archetypes. The table memory comes from the totals of
		 * the last pass of the memory query. Runs every frame, as every pass adds to those totals and only reading them resets them.
		 */
		void WriteSyncedStats();
		void RefreshRegistryAllocatedSize();

		/**
		 * Adds or removes the activity rows that tell debug tooling the info rows or statistics are still catching up, and refreshes
		 * the progress of the info rows.
		 */
		void UpdateTableInfoRowsActivity();
		void UpdateStatsActivity();
		RowHandle AddActivity(const FText& Description, bool bWithProgress);
		void RemoveActivity(RowHandle& Activity);

		int32 ConvertTableHandleToIndex(const TableHandle InTableHandle) const;
		int32 GetTableChunkSize(const FName& TableName) const;
		void RemoveTableIdTag(FMassArchetypeCompositionDescriptor& Composition);

		TArray<FTableInfo> Tables; // Contains tables and variants.
		TMap<FName, TableHandle> NameLookup; // Only includes tables.
		TMap<FMassArchetypeHandle, TableHandle> MassLookup; // Includes tables and variants.
		// Tables whose info row still needs to be created or refreshed. Only used while info rows exist.
		TArray<TableHandle> PendingTableInfoRows;
		// The second buffer UpdateTableInfoRows swaps the pending list into, so both keep their capacity between runs. Empty between
		// calls.
		TArray<TableHandle> InProgressTableInfoRows;
		TableHandle TableInfoTable = InvalidTableHandle;
		FHierarchyHandle TableInfoHierarchy;
		QueryHandle CountSyncQuery = InvalidQueryHandle;
		QueryHandle MemorySyncQuery = InvalidQueryHandle;
		FStatRows StatRows;
		// Heap memory of the containers inside every FTableInfo, adjusted where one of them changes so no walk over the tables is needed.
		SIZE_T TableInfoAllocatedSize = 0;
		// Heap memory of the containers above, only refreshed by UpdateStats while table memory is tracked as that's the only time
		// it's reported.
		SIZE_T RegistryAllocatedSize = 0;
		// The memory the data storage spends on keeping track of the tables, as last found by UpdateStats.
		SIZE_T TedsBookkeepingMemory = 0;
		// The number of tables of each type, counted up to CountedTableCount.
		int32 TableCountPerType[FStatRows::TableTypeCount] = {};
		int32 CountedTableCount = 0;
		// The step the next call to UpdateStats starts at.
		EStatsStep NextStatsStep = EStatsStep::ForgetRemovedStats;
		// The steps UpdateStats has left to run before it has completed a full cycle since the options last changed.
		int32 StatsStepsUntilSynced = 0;
		// Rows in the debug activity table reporting the work above while it's ongoing. Invalid at all other times.
		RowHandle TableInfoRowsActivity = InvalidRowHandle;
		RowHandle StatsActivity = InvalidRowHandle;
		// The info rows written since TableInfoRowsActivity was added.
		int32 WrittenTableInfoRowCount = 0;
		// Totalled by the last pass of the memory query, which runs its chunks in parallel.
		std::atomic<uint64> SyncedTotalMemory = 0;
		std::atomic<uint64> SyncedMassBookkeepingMemory = 0;
		std::atomic<uint64> SyncedWastedMemory = 0;
		// The number of enables of each option that haven't been released yet.
		int32 TableMirroringEnableCount = 0;
		int32 TableMemoryTrackingEnableCount = 0;

		FDelegateHandle OnNewArchetypeEventHandle;
		FDelegateHandle StatsUpdateHandle;
		ICoreProvider& DataStorage;
		FMassEntityManager& MassEntityManager;
		FDynamicColumnGenerator& DynamicColumns;

		bool bRegisteringNewTable = false;
		// The options the info rows are set up for. They trail the enable counts until UpdateTableInfoRows applies a change, and
		// are set once the info table has been set up.
		bool bIsMirroringTables = false;
		bool bIsTrackingTableMemory = false;
	};
} // namespace UE::Editor::DataStorage
