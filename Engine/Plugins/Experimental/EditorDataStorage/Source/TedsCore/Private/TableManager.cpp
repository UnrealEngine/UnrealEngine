// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TableManager.h"

#include <cinttypes>
#include "Algo/Unique.h"
#include "DataStorage/Debug/Log.h"
#include "DynamicColumnGenerator.h"
#include "EditorDataStorageSettings.h"
#include "Elements/Columns/ActivityColumns.h"
#include "Elements/Columns/StatColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContract.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Internationalization.h"
#include "Mass/Debugger.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityRelations.h"
#include "Mass/TestableEnsures.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "TypedElementUtils.h"

#define LOCTEXT_NAMESPACE "TableManager"

namespace UE::Editor::DataStorage
{
	static const FName TableInfoTableName("Editor_TableInfoTable");
	static const FName MirrorTableInfoTableName("Editor_TableInfoTable_Mirror");
	static const FName MemoryTableInfoTableName("Editor_TableInfoTable_Memory");
	static const FName MirrorAndMemoryTableInfoTableName("Editor_TableInfoTable_MirrorAndMemory");
	static const FName TableInfoRowsTaskName("TEDS Table Info Refresh");
	static const FName TableStatsTaskName("TEDS Table Stats Refresh");
	static constexpr int32 FirstTableTypeIndex = static_cast<int32>(ETableType::Declared);

	namespace Private
	{
		struct FStatDefinition
		{
			FName Name;
			FText Description;
		};
	} // namespace Private

	FTableManager::FTableManager(ICoreProvider& InDataStorage, FMassEntityManager& InMassEntityManager,
		FDynamicColumnGenerator& InDynamicColumns)
		: DataStorage(InDataStorage)
		, MassEntityManager(InMassEntityManager)
		, DynamicColumns(InDynamicColumns)
	{
		OnNewArchetypeEventHandle = InMassEntityManager.GetOnNewArchetypeEvent().AddRaw(this, &FTableManager::OnNewArchetype);
		// Registered for the lifetime of the manager, as the first task is what applies option changes and so has to run before any
		// info rows exist, and the second removes the statistics again after the last option is disabled. They're separate tasks so
		// the scheduler shares the time between them, rather than the statistics waiting for every pending info row.
		InDataStorage.RegisterCooperativeUpdate(TableInfoRowsTaskName, ICoreProvider::ECooperativeTaskPriority::Low,
			[this](FTimespan TimeAllowance)
			{
				UpdateTableInfoRows(TimeAllowance);
			});
		InDataStorage.RegisterCooperativeUpdate(TableStatsTaskName, ICoreProvider::ECooperativeTaskPriority::Low,
			[this](FTimespan TimeAllowance)
			{
				UpdateStats(TimeAllowance);
			});
	}

	FTableManager::~FTableManager()
	{
		MassEntityManager.GetOnNewArchetypeEvent().Remove(OnNewArchetypeEventHandle);
		Clear();
	}

	void FTableManager::Clear()
	{
		// The callbacks outlive this manager in the data storage, so they're removed here rather than left to fire into it after a
		// reset. The sync queries aren't unregistered as the query store is cleared or destroyed alongside this manager.
		DataStorage.UnregisterCooperativeUpdate(TableInfoRowsTaskName);
		DataStorage.UnregisterCooperativeUpdate(TableStatsTaskName);
		if (HasTableInfoRows())
		{
			DataStorage.OnUpdate().Remove(StatsUpdateHandle);
			StatsUpdateHandle.Reset();
			CountSyncQuery = InvalidQueryHandle;
			MemorySyncQuery = InvalidQueryHandle;
			bIsMirroringTables = false;
			bIsTrackingTableMemory = false;
		}
		TableMirroringEnableCount = 0;
		TableMemoryTrackingEnableCount = 0;
		Tables.Reset();
		NameLookup.Reset();
		MassLookup.Reset();
		PendingTableInfoRows.Reset();
		InProgressTableInfoRows.Reset();
		TableInfoTable = InvalidTableHandle;
		TableInfoHierarchy = FHierarchyHandle();
		StatRows = FStatRows();
		for (int32& TableCountForType : TableCountPerType)
		{
			TableCountForType = 0;
		}
		CountedTableCount = 0;
		TedsBookkeepingMemory = 0;
		NextStatsStep = EStatsStep::ForgetRemovedStats;
		StatsStepsUntilSynced = 0;
		// Forgotten rather than removed, like the info rows, as the rows are cleared alongside this manager.
		TableInfoRowsActivity = InvalidRowHandle;
		StatsActivity = InvalidRowHandle;
		WrittenTableInfoRowCount = 0;
		TableInfoAllocatedSize = 0;
		RegistryAllocatedSize = 0;
	}

	void FTableManager::EnableTableMirroring(bool bEnabled)
	{
		TableMirroringEnableCount = bEnabled ? TableMirroringEnableCount + 1 : TableMirroringEnableCount - 1;
		ensureMsgf(TableMirroringEnableCount >= 0, TEXT("Table mirroring was disabled more often than it was enabled."));
		// Clamped so an unbalanced disable can't push the count negative and swallow a later enable.
		TableMirroringEnableCount = FMath::Max(TableMirroringEnableCount, 0);
		// The hierarchy is registered straight away rather than when the change is applied, as tools look it up right after the
		// enable. Registering it doesn't depend on the statistics, so it's safe during startup.
		if (bEnabled)
		{
			TableInfoHierarchy = GetOrCreateTableInfoHierarchy();
		}
	}

	bool FTableManager::IsTableMirroringEnabled() const
	{
		return TableMirroringEnableCount > 0;
	}

	void FTableManager::EnableTableMemoryTracking(bool bEnabled)
	{
		TableMemoryTrackingEnableCount = bEnabled ? TableMemoryTrackingEnableCount + 1 : TableMemoryTrackingEnableCount - 1;
		ensureMsgf(TableMemoryTrackingEnableCount >= 0, TEXT("Table memory tracking was disabled more often than it was enabled."));
		// Clamped so an unbalanced disable can't push the count negative and swallow a later enable.
		TableMemoryTrackingEnableCount = FMath::Max(TableMemoryTrackingEnableCount, 0);
	}

	bool FTableManager::IsTableMemoryTrackingEnabled() const
	{
		return TableMemoryTrackingEnableCount > 0;
	}

	void FTableManager::UpdateTableInfoRows(FTimespan TimeAllowance)
	{
		// Taken before the option changes are applied so they count against the allowance as well.
		const double EndTime = FPlatformTime::Seconds() + TimeAllowance.GetTotalSeconds();

		// Option changes are applied here rather than when they're requested, so enabling several options at once sets up the info
		// table for all of them directly, and nothing is set up before the data storage has finished initializing.
		if (bIsMirroringTables != IsTableMirroringEnabled() || bIsTrackingTableMemory != IsTableMemoryTrackingEnabled())
		{
			RebuildTableInfoRows();
			// The rebuild queues every table again, so rows written for the previous pass no longer count as progress.
			WrittenTableInfoRowCount = 0;
			// The steps up to the start of the next cycle plus a full cycle, as a step relies on what earlier steps in the same cycle
			// set up.
			const int32 StatsStepCount = static_cast<int32>(EStatsStep::Count);
			StatsStepsUntilSynced = (StatsStepCount - static_cast<int32>(NextStatsStep)) % StatsStepCount + StatsStepCount;
		}

		if (HasTableInfoRows() && !PendingTableInfoRows.IsEmpty() && FPlatformTime::Seconds() < EndTime)
		{
			// Swapped out because writing a row can queue further tables, which would invalidate an iterator over the pending list.
			Swap(PendingTableInfoRows, InProgressTableInfoRows);
			// Sources are queued again for every variant they gain, so duplicates are the common case. Removing them here keeps
			// the cost off the archetype creation path, where the entries are added.
			InProgressTableInfoRows.Sort();
			InProgressTableInfoRows.SetNum(Algo::Unique(InProgressTableInfoRows), EAllowShrinking::No);

			// The time is checked after each write so every run makes progress, even on an allowance too small for a single row.
			TArray<TableHandle>::TConstIterator Iterator = InProgressTableInfoRows.CreateConstIterator();
			do
			{
				WriteTableInfoRow(*Iterator);
				++Iterator;
			}
			while (Iterator && FPlatformTime::Seconds() < EndTime);
			WrittenTableInfoRowCount += Iterator.GetIndex();
			PendingTableInfoRows.Append(MakeArrayView(InProgressTableInfoRows).RightChop(Iterator.GetIndex()));
			InProgressTableInfoRows.Reset();
		}

		UpdateTableInfoRowsActivity();
	}

	bool FTableManager::IsTableValid(TableHandle Table) const
	{
		return Table != InvalidTableHandle && Table < Tables.Num();
	}

	TableHandle FTableManager::Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName)
	{
		return Register(ColumnList, TableName, {});
	}

	TableHandle FTableManager::Register(
		TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName, FTableRegistrationOptions Options)
	{
		// Add table id tag.
		const UScriptStruct* TableIdTag = DynamicColumns.GenerateColumn(*FTableIdDynamicTag::StaticStruct(), TableName).Type;
		checkf(TableIdTag, TEXT("Failed to generate table ID tag for table '%s'"), *TableName.ToString());

		// Add table derivative tag. A table at depth N inherits its sources' tags, carrying N+1 of them, so width grows with depth.
		const UScriptStruct* TableDerivativeTag = DynamicColumns.GenerateColumn(*FTableDerivativeDynamicTag::StaticStruct(), TableName).Type;
		checkf(TableDerivativeTag, TEXT("Failed to generate table derivative tag for table '%s'"), *TableName.ToString());

		const ETableType Type = IsTableValid(Options.SourceTable) ? ETableType::Derivative : ETableType::Declared;
		return Register(ColumnList, TableName, Options, Type, TableIdTag, TableDerivativeTag);
	}

	TableHandle FTableManager::Register(TConstArrayView<const UScriptStruct*> ColumnList,
		TConstArrayView<Queries::TRelation<Queries::ERelationMatch::IsIn>> Relations, const FName& TableName,
		FTableRegistrationOptions Options)
	{
		TArray<const UScriptStruct*, TInlineAllocator<64>> ColumnsWithRelations(ColumnList);
		for (const Queries::TRelation<Queries::ERelationMatch::IsIn>& Relation : Relations)
		{
			const RelationTypeHandle RelationType = Relation.RelationType != InvalidRelationTypeHandle
				? Relation.RelationType
				: DataStorage.FindRelationType(Relation.RelationName);
			const UScriptStruct* RelationTag = DataStorage.GetRelationTag(RelationType);
			if (testableEnsureMsgf(RelationTag, "Table '%ls' lists a relation type that isn't registered (name '%ls', handle %llu).",
				*TableName.ToString(), *Relation.RelationName.ToString(), Relation.RelationType))
			{
				ColumnsWithRelations.AddUnique(RelationTag);
			}
		}
		return Register(ColumnsWithRelations, TableName, Options);
	}

	TableHandle FTableManager::Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName,
		FTableRegistrationOptions Options, ETableType Type, TNonNullPtr<const UScriptStruct> IdTag,
		TNonNullPtr<const UScriptStruct> DerivativeTag)
	{
		// Variants are created from OnNewArchetype, which links them into their source's variant list, so they can't be
		// registered through here.
		checkf(Type != ETableType::Variant, TEXT("Table '%s' can't be registered as a variant."), *TableName.ToString());
		// The table info sync queries read the table list from worker threads, which is only safe while it doesn't change during
		// processing.
		ensureMsgf(!MassEntityManager.IsProcessing(),
			TEXT("Table '%s' is registered while queries are being processed, which races the queries that read the table list."),
			*TableName.ToString());
		checkf(!NameLookup.Contains(TableName), TEXT("Table '%s' has already been registered with the editor data storage."),
			*TableName.ToString());
		TableHandle Result = Tables.Num();

		FMassArchetypeCompositionDescriptor Composition;
		if (Type == ETableType::Derivative)
		{
			checkf(IsTableValid(Options.SourceTable),
				TEXT("Unable to register derivative table '%s' because it wasn't given a valid source table."), *TableName.ToString());
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Options.SourceTable);
			FTableInfo& TableInfo = Tables[TableHandleAsIndex];
			const SIZE_T DerivativesSize = TableInfo.Derivatives.GetAllocatedSize();
			TableInfo.Derivatives.Add(Result);
			TableInfoAllocatedSize += TableInfo.Derivatives.GetAllocatedSize() - DerivativesSize;
			Composition = MassEntityManager.GetArchetypeComposition(TableInfo.Archetype);
			// Only the source's id tag is stripped; its derivative tag, and those of every table above it, stay on this table.
			// That inherited chain lets a query scoped to a table match all its derivatives through a single tag, including
			// derivatives registered after the query was built. Sources can't work that way because their id tags are removed
			// here, so upward scopes walk the Source chain at registration time instead, which is safe as Source never changes.
			RemoveTableIdTag(Composition);

			UE_LOGF(LogEditorDataStorage, VeryVerbose, "New table derivative '%ls' from template '%ls",
				*TableName.ToString(),
				*TableInfo.Name.ToString());
		}
		else
		{
			// Compared against the invalid handle rather than using IsTableValid, as an out of range handle isn't valid but
			// would still be stored as this table's source.
			checkf(Options.SourceTable == InvalidTableHandle,
				TEXT("Table '%s' isn't a derivative so it can't be given a source table."), *TableName.ToString());

			UE_LOGF(LogEditorDataStorage, VeryVerbose, "New table '%ls'", *TableName.ToString());
		}

		FMassArchetypeCreationParams ArchetypeCreationParams;
		ArchetypeCreationParams.DebugName = TableName;
		ArchetypeCreationParams.ChunkMemorySize = Options.MemorySize == 0 ? GetTableChunkSize(TableName) : Options.MemorySize;

		for (const UScriptStruct* Column : ColumnList)
		{
			Composition.Add(Column);
		}
		Composition.Add(IdTag);
		if (IdTag != DerivativeTag)
		{
			Composition.Add(DerivativeTag);
		}

		bRegisteringNewTable = true;
		FMassArchetypeHandle Archetype = MassEntityManager.CreateArchetype(Composition, ArchetypeCreationParams);
		bRegisteringNewTable = false;

		Tables.Emplace(FTableInfo
			{
				.Archetype = Archetype,
				.Name = TableName,
				.Type = Type,
				.IdTag = IdTag,
				.DerivativeTag = DerivativeTag,
				.Source = Options.SourceTable,
			});
		NameLookup.Add(TableName, Result);
		checkf(!MassLookup.Contains(Archetype),
			TEXT("Table '%s' resolved to an archetype already owned by another table."), *TableName.ToString());
		MassLookup.Add(Archetype, Result);
		if (HasTableInfoRows())
		{
			// Queued rather than written so the source's info row, which may still be waiting in the queue, is written first.
			PendingTableInfoRows.Add(Result);
			if (Type == ETableType::Derivative)
			{
				PendingTableInfoRows.Add(Options.SourceTable);
			}
		}
		return Result;
	}

	TableHandle FTableManager::Find(const FName& Name) const
	{
		const TableHandle* TableHandle = NameLookup.Find(Name);
		return TableHandle ? *TableHandle : InvalidTableHandle;
	}

	TableHandle FTableManager::Find(const FMassArchetypeHandle& Archetype) const
	{
		const TableHandle* TableHandle = MassLookup.Find(Archetype);
		return TableHandle ? *TableHandle : InvalidTableHandle;
	}

	TableHandle FTableManager::Find(RowHandle Row) const
	{
		return Find(MassEntityManager.GetArchetypeForEntity(FMassEntityHandle::FromNumber(Row.AsNumber())));
	}

	void FTableManager::List(TFunctionRef<void(TableHandle)> Callback) const
	{
		int32 TableCount = Tables.Num();
		for (int32 Table = 0; Table < TableCount; Table++)
		{
			Callback(Table);
		}
	}

	void FTableManager::List(ETableType TableType, TFunctionRef<void(TableHandle)> Callback) const
	{
		int32 Table = 0;
		for (const FTableInfo& TableInfo : Tables)
		{
			if (TableInfo.Type == TableType)
			{
				Callback(Table);
			}
			Table++;
		}
	}

	void FTableManager::ListColumns(TableHandle Table, TFunctionRef<bool(const UScriptStruct*)> Callback) const
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			MassEntityManager.ForEachArchetypeElementType(Tables[TableHandleAsIndex].Archetype, Callback);
		}
	}

	bool FTableManager::HasColumns(TableHandle Table, TConstArrayView<const UScriptStruct*> Columns) const
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			// Read the archetype's bit set directly. A composition descriptor is returned by value and carries five further
			// bitsets it never populates, so going through one copies and destroys all six to answer what is a bit test.
			const FMassElementBitSet& Composition = Tables[TableHandleAsIndex].Archetype.GetCompositionBitSetChecked();
			for (const UScriptStruct* Column : Columns)
			{
				if (!Composition.Contains(Column))
				{
					return false;
				}
			}
			return true;
		}
		else
		{
			return false;
		}
	}

	FTableInfoView FTableManager::GetInfo(TableHandle Table) const
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			const FTableInfo& Info = Tables[TableHandleAsIndex];
			return FTableInfoView
			{
				.Variants = Info.Variants,
				.Derivatives = Info.Derivatives,
				.Name = Info.Name,
				.Type = Info.Type,
				.IdTag = Info.IdTag,
				.DerivativeTag = Info.DerivativeTag,
				.Source = Info.Source
			};
		}
		else
		{
			return FTableInfoView();
		}
	}

	void FTableManager::ListRows(TableHandle Table, TFunctionRef<void (FRowHandleArrayView)> Callback) const
	{
		if (FMassArchetypeHandle Archetype = GetArchetype(Table); Archetype.IsValid())
		{
			MassEntityManager.ForEachArchetypeChunkEntityList(Archetype,
				[&Callback](TConstArrayView<FMassEntityHandle> EntityHandles)
				{
					Callback(FRowHandleArrayView(MassEntitiesToRowsConversion(EntityHandles), FRowHandleArrayView::EFlags::IsUnique));
				});
		}
	}

	void FTableManager::RemoveAllRows(TableHandle Table)
	{
		if (IsTableValid(Table))
		{
			const UScriptStruct* IdTag = Tables[ConvertTableHandleToIndex(Table)].IdTag;
			// Removing relation rows in bulk would skip the bookkeeping DestroyRelation does for them.
			if (ensureMsgf(!IdTag->IsChildOf(FMassRelation::StaticStruct()),
				TEXT("Attempting to remove all rows from a relation table. Use DestroyRelation instead.")))
			{
				DataStorage.RemoveAllRowsWithColumns({ IdTag });
			}
		}
	}

	void FTableManager::RegisterForeignKey(TableHandle Table, const FName& Domain, Queries::TConstQueryFunction<FForeignKey> KeyConstructor)
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			FTableInfo::ForeignKeyMap& ForeignKeyConstructors = Tables[TableHandleAsIndex].ForeignKeyConstructors;
			const SIZE_T ForeignKeyConstructorsSize = ForeignKeyConstructors.GetAllocatedSize();
			ForeignKeyConstructors.FindOrAdd(Domain) = MoveTemp(KeyConstructor);
			TableInfoAllocatedSize += ForeignKeyConstructors.GetAllocatedSize() - ForeignKeyConstructorsSize;
		}
	}

	Queries::EFlowControl FTableManager::BuildForeignKeys(TArrayView<FForeignKey> Results, const FName& Domain,
		Queries::TForwardingConstQueryContext<Queries::CurrentTableInfo> Contract, Queries::IQueryFunctionResponse& Response) const
	{
		using namespace UE::Editor::DataStorage::Queries;

		struct FQueryResult : TResult<FForeignKey>
		{
			TArrayView<FForeignKey> Results;
			int32 Index = 0;
			virtual void Add(RowHandle, FForeignKey Key) override
			{
				Results[Index++] = MoveTemp(Key);
			}
		};

		FQueryResult QueryResult;
		QueryResult.Results = Results;

		TableHandle Table = Contract.GetCurrentTable();
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			const FTableInfo* TableInfo = &Tables[TableHandleAsIndex];
			const TConstQueryFunction<FForeignKey>* KeyConstructor = TableInfo->ForeignKeyConstructors.Find(Domain);
			while(true)
			{
				if (KeyConstructor)
				{
					return KeyConstructor->Call<
						EFunctionCallConfig::VerifyCapabilityCompatibility |
						EFunctionCallConfig::ReportCapabilityCompatibility |
						EFunctionCallConfig::VerifyColumns
					>(QueryResult, Contract, Response);
				}
				else if (IsTableValid(TableInfo->Source))
				{
					TableHandleAsIndex = ConvertTableHandleToIndex(TableInfo->Source);
					checkf(TableHandleAsIndex < Tables.Num(),
						TEXT("Unable to retrieve internal archetype in editor storage because table handle %" PRIu64 " is invalid."), Table);
					TableInfo = &Tables[TableHandleAsIndex];
					KeyConstructor = TableInfo->ForeignKeyConstructors.Find(Domain);
				}
				else
				{
					break;
				}
			}
		}
		return Queries::EFlowControl::Break;
	}

	void FTableManager::ListForeignKeyDomains(TableHandle Table, bool bIncludeSources, TFunctionRef<void(const FName&)> Callback) const
	{
		using ForeignKeyMapConstIterator = FTableInfo::ForeignKeyMap::TConstIterator;

		while (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			const FTableInfo& TableInfo = Tables[TableHandleAsIndex];
			for (ForeignKeyMapConstIterator It = TableInfo.ForeignKeyConstructors.CreateConstIterator(); It; ++It)
			{
				Callback(It.Key());
			}

			Table = bIncludeSources ? TableInfo.Source : InvalidTableHandle;
		}
	}

	FMassArchetypeHandle FTableManager::GetArchetype(TableHandle Table) const
	{
		return IsTableValid(Table)
			? Tables[ConvertTableHandleToIndex(Table)].Archetype
			: FMassArchetypeHandle();
	}

	SIZE_T FTableManager::GetAllocatedSize() const
	{
		return RegistryAllocatedSize + TableInfoAllocatedSize;
	}

	bool FTableManager::HasTableInfoRows() const
	{
		return bIsMirroringTables || bIsTrackingTableMemory;
	}

	void FTableManager::RebuildTableInfoRows()
	{
		RemoveTableInfoRows();
		CreateTableInfoRows();
	}

	void FTableManager::CreateTableInfoRows()
	{
		const bool bMirrorTables = IsTableMirroringEnabled();
		const bool bTrackTableMemory = IsTableMemoryTrackingEnabled();
		if (bMirrorTables || bTrackTableMemory)
		{
			// Registered before the options are set so the backfill below picks these tables up like any other table.
			TableInfoTable = GetOrCreateTableInfoTable(bMirrorTables, bTrackTableMemory);
			if (bMirrorTables)
			{
				TableInfoHierarchy = GetOrCreateTableInfoHierarchy();
			}
			bIsMirroringTables = bMirrorTables;
			bIsTrackingTableMemory = bTrackTableMemory;

			// Queued rather than written so the backfill is spread over as many updates as the time allowance requires. Queued in
			// registration order, so every source is written before anything based on it.
			const int32 TableCount = Tables.Num();
			PendingTableInfoRows.Reserve(TableCount);
			for (int32 Table = 0; Table < TableCount; ++Table)
			{
				PendingTableInfoRows.Add(Table);
			}

			if (bMirrorTables)
			{
				RegisterCountSyncQuery();
			}
			if (bTrackTableMemory)
			{
				RegisterMemorySyncQuery();
			}
			StatsUpdateHandle = DataStorage.OnUpdate().AddRaw(this, &FTableManager::WriteSyncedStats);
		}
	}

	void FTableManager::RemoveTableInfoRows()
	{
		if (HasTableInfoRows())
		{
			bIsMirroringTables = false;
			bIsTrackingTableMemory = false;
			DataStorage.OnUpdate().Remove(StatsUpdateHandle);
			StatsUpdateHandle.Reset();
			UnregisterSyncQueries();
			PendingTableInfoRows.Reset();
			RemoveAllRows(TableInfoTable);
			for (FTableInfo& TableInfo : Tables)
			{
				TableInfo.InfoRow = InvalidRowHandle;
			}
		}
	}

	void FTableManager::OnNewArchetype(const FMassArchetypeHandle& Archetype)
	{
		if (!bRegisteringNewTable)
		{
			const UScriptStruct* TableIdTag = nullptr;
			const UScriptStruct* RelationTag = nullptr;

			const FMassElementBitSet& Columns = Archetype.GetCompositionBitSetChecked();
			Columns.ExportTypes([&TableIdTag, &RelationTag](const UScriptStruct* Type)
				{
					if (Type->IsChildOf(FTableIdDynamicTag::StaticStruct()))
					{
						TableIdTag = Type;
						// The id tag is the minimal amount of information needed, so stop scanning.
						return false;
					}
					else if (Type->IsChildOf(FMassRelation::StaticStruct()))
					{
						RelationTag = Type;
					}
					return true;
				});

			// Relation entity archetypes are created by Mass's FRelationManager and don't carry TEDS table tags. The root table is
			// claimed by RegisterRelationType, so anything arriving here is an additional archetype for that relation, for instance
			// after a column was added to a relation row, and becomes a variant of the root.
			if (!TableIdTag && RelationTag)
			{
				FName RelationName = FName(RelationTag->GetName());
				TableHandle Root = Find(RelationName);
				// Only relations registered with TEDS own a table. Any other relation, including those Mass registers for itself, is
				// deliberately left without one. The tag comparison guards against an unrelated table having claimed the same name.
				if (IsTableValid(Root) && Tables[ConvertTableHandleToIndex(Root)].IdTag == RelationTag)
				{
					// Relation archetypes carry only their relation tag, so it serves as both the id and the derivative tag, matching
					// the root. Copying a source table's generated DerivativeTag would add a requirement no relation row satisfies.
					int32 NewTable = Tables.Emplace(FTableInfo
						{
							.Archetype = Archetype,
							.Name = RelationName,
							.Type = ETableType::Variant,
							.IdTag = RelationTag,
							.DerivativeTag = RelationTag,
							.Source = Root
						});
					MassLookup.Add(Archetype, NewTable);
					TArray<TableHandle>& RootVariants = Tables[ConvertTableHandleToIndex(Root)].Variants;
					const SIZE_T RootVariantsSize = RootVariants.GetAllocatedSize();
					RootVariants.Add(NewTable);
					TableInfoAllocatedSize += RootVariants.GetAllocatedSize() - RootVariantsSize;
					if (HasTableInfoRows())
					{
						// Queued rather than written because this runs inside Mass archetype creation, where adding a row reenters Mass.
						PendingTableInfoRows.Add(NewTable);
						PendingTableInfoRows.Add(Root);
					}
					UE_LOGF(LogEditorDataStorage, VeryVerbose, "New relation table variant for '%ls'", *RelationName.ToString());
				}
				return;
			}

			checkf(TableIdTag, TEXT("Expected a table tag to be on a variant archetype. This function shouldn't be called on new archetypes."));
			const FName SourceFName = ColumnUtils::GetDynamicColumnIdentifier(TableIdTag);
			TableHandle Source = Find(SourceFName);
			checkf(IsTableValid(Source), TEXT("Unable to register a table variant because source table '%s' wasn't found."), *SourceFName.ToString());
			// Reserve up front so the Emplace below can't reallocate Tables and leave SourceTableInfo dangling.
			Tables.Reserve(Tables.Num() + 1);
			FTableInfo& SourceTableInfo = Tables[ConvertTableHandleToIndex(Source)];
			checkf(SourceTableInfo.IdTag == TableIdTag,
				TEXT("Unable to register a table variant because source table '%s' doesn't have the same table tag as the variant."), *SourceFName.ToString());
			int32 NewTable = Tables.Emplace(FTableInfo
				{
					.Archetype = Archetype,
					.Name = SourceFName,
					.Type = ETableType::Variant,
					.IdTag = TableIdTag,
					.DerivativeTag = SourceTableInfo.DerivativeTag,
					.Source = Source,
				});
			MassLookup.Add(Archetype, NewTable);
			const SIZE_T SourceVariantsSize = SourceTableInfo.Variants.GetAllocatedSize();
			SourceTableInfo.Variants.Add(NewTable);
			TableInfoAllocatedSize += SourceTableInfo.Variants.GetAllocatedSize() - SourceVariantsSize;
			if (HasTableInfoRows())
			{
				PendingTableInfoRows.Add(NewTable);
				PendingTableInfoRows.Add(Source);
			}

			UE_LOGF(LogEditorDataStorage, VeryVerbose, "New table variant for '%ls'", *SourceFName.ToString());
		}
	}

	TableHandle FTableManager::GetOrCreateTableInfoTable(bool bMirrorTables, bool bTrackTableMemory)
	{
		// The base table holds the column every info row shares, with a derivative for each combination of options adding the columns
		// those options fill in.
		TableHandle BaseTable = Find(TableInfoTableName);
		if (BaseTable == InvalidTableHandle)
		{
			BaseTable = DataStorage.RegisterTable<FTableHandleColumn>(TableInfoTableName);
		}

		const FTableRegistrationOptions Options{ .SourceTable = BaseTable };
		TableHandle Table = InvalidTableHandle;
		if (bMirrorTables && bTrackTableMemory)
		{
			Table = Find(MirrorAndMemoryTableInfoTableName);
			if (Table == InvalidTableHandle)
			{
				Table = DataStorage.RegisterTable<
					FTypedElementLabelColumn,
					FTableTypeColumn,
					FTableChildCountColumn,
					FTableColumnCountColumn,
					FTableRowCountColumn,
					FTableChunkConfigColumn,
					FTableChunkCountColumn,
					FTableDrainCountColumn,
					FTableMemoryColumn>(MirrorAndMemoryTableInfoTableName, Options);
			}
		}
		else if (bMirrorTables)
		{
			Table = Find(MirrorTableInfoTableName);
			if (Table == InvalidTableHandle)
			{
				Table = DataStorage.RegisterTable<
					FTypedElementLabelColumn,
					FTableTypeColumn,
					FTableChildCountColumn,
					FTableColumnCountColumn,
					FTableRowCountColumn,
					FTableChunkConfigColumn,
					FTableChunkCountColumn,
					FTableDrainCountColumn>(MirrorTableInfoTableName, Options);
			}
		}
		else if (bTrackTableMemory)
		{
			Table = Find(MemoryTableInfoTableName);
			if (Table == InvalidTableHandle)
			{
				Table = DataStorage.RegisterTable<FTableMemoryColumn>(MemoryTableInfoTableName, Options);
			}
		}
		return Table;
	}

	FHierarchyHandle FTableManager::GetOrCreateTableInfoHierarchy()
	{
		FHierarchyHandle Hierarchy = DataStorage.FindHierarchyByName(TableInfoHierarchyName);
		if (!DataStorage.IsValidHierarchyHandle(Hierarchy))
		{
			FHierarchyRegistrationParams RegistrationParameters;
			RegistrationParameters.Name = TableInfoHierarchyName;
			RegistrationParameters.Backend = FHierarchyRegistrationParams::EBackend::Relations;
			Hierarchy = DataStorage.RegisterHierarchy(RegistrationParameters);
		}
		return Hierarchy;
	}

	void FTableManager::WriteTableInfoRow(TableHandle Table)
	{
		const int32 TableIndex = ConvertTableHandleToIndex(Table);
		RowHandle Row = Tables[TableIndex].InfoRow;
		// The row is created again if it was removed by something other than this manager.
		if (Row == InvalidRowHandle || !DataStorage.IsRowAssigned(Row))
		{
			Row = DataStorage.AddRow(TableInfoTable);
			// Adding a row can flush deferred work that registers tables and moves the table list, so the entry is looked up again.
			FTableInfo& TableInfo = Tables[TableIndex];
			TableInfo.InfoRow = Row;
			// A table's source never changes, so the parent only has to be set once. A source is always registered before
			// anything based on it, so its info row exists by the time this runs.
			if (bIsMirroringTables && IsTableValid(TableInfo.Source))
			{
				DataStorage.SetParentRow(TableInfoHierarchy, Row, Tables[ConvertTableHandleToIndex(TableInfo.Source)].InfoRow);
			}
		}

		// Rows are created in the info table for the enabled options, so the columns of those options are present unless something
		// outside of this manager removed them, in which case it's reported and the write is skipped.
		FTableHandleColumn* HandleColumn = DataStorage.GetColumn<FTableHandleColumn>(Row);
		if (ensureMsgf(HandleColumn, TEXT("Table info row is missing its %s column."), *FTableHandleColumn::StaticStruct()->GetName()))
		{
			HandleColumn->Table = Table;
		}
		if (bIsMirroringTables)
		{
			WriteTableMirrorColumns(Table, Row);
		}
	}

	void FTableManager::WriteTableMirrorColumns(TableHandle Table, RowHandle Row)
	{
		const FTableInfo& TableInfo = Tables[ConvertTableHandleToIndex(Table)];
		FTypedElementLabelColumn* LabelColumn = DataStorage.GetColumn<FTypedElementLabelColumn>(Row);
		if (ensureMsgf(LabelColumn, TEXT("Table info row is missing its %s column."), *FTypedElementLabelColumn::StaticStruct()->GetName()))
		{
			LabelColumn->Label = TableInfo.Name.ToString();
		}

		FTableTypeColumn* TypeColumn = DataStorage.GetColumn<FTableTypeColumn>(Row);
		if (ensureMsgf(TypeColumn, TEXT("Table info row is missing its %s column."), *FTableTypeColumn::StaticStruct()->GetName()))
		{
			TypeColumn->Type = TableInfo.Type;
		}

		FTableChildCountColumn* ChildCount = DataStorage.GetColumn<FTableChildCountColumn>(Row);
		if (ensureMsgf(ChildCount, TEXT("Table info row is missing its %s column."), *FTableChildCountColumn::StaticStruct()->GetName()))
		{
			ChildCount->VariantCount = TableInfo.Variants.Num();
			ChildCount->DerivativeCount = TableInfo.Derivatives.Num();
		}

		FTableColumnCountColumn* ColumnCountColumn = DataStorage.GetColumn<FTableColumnCountColumn>(Row);
		if (ensureMsgf(ColumnCountColumn, TEXT("Table info row is missing its %s column."),
			*FTableColumnCountColumn::StaticStruct()->GetName()))
		{
			int32 ColumnCount = 0;
			ListColumns(Table, [&ColumnCount](const UScriptStruct*)
				{
					++ColumnCount;
					return true;
				});
			ColumnCountColumn->ColumnCount = ColumnCount;
		}

		FTableChunkConfigColumn* ChunkConfig = DataStorage.GetColumn<FTableChunkConfigColumn>(Row);
		if (ensureMsgf(ChunkConfig, TEXT("Table info row is missing its %s column."), *FTableChunkConfigColumn::StaticStruct()->GetName()))
		{
			// The settings only provide the size registration starts from, so the archetype is the only place the size it
			// ended up with can be read.
			// Mass only provides archetype stats in builds with entity debugging, so elsewhere the values stay zero.
			UE::Mass::Debug::FArchetypeStats ArchetypeStats;
#if WITH_MASSENTITY_DEBUG
			FMassDebugger::GetArchetypeEntityStats(TableInfo.Archetype, ArchetypeStats);
#endif // WITH_MASSENTITY_DEBUG
			ChunkConfig->ChunkMemorySize = static_cast<int32>(ArchetypeStats.ChunkMemorySize);
			ChunkConfig->RowsPerChunk = ArchetypeStats.EntitiesCountPerChunk;
		}
	}

	void FTableManager::RegisterCountSyncQuery()
	{
		using namespace UE::Editor::DataStorage::Queries;

		CountSyncQuery = DataStorage.RegisterQuery(
			Select(
				TEXT("Sync table counts"),
				FProcessor(EQueryTickPhase::FrameEnd,
					DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
					.SetExecutionMode(EExecutionMode::ThreadedChunks),
				[this](IQueryContext& Context, const FTableHandleColumn* TableHandles, FTableRowCountColumn* RowCounts,
					FTableChunkCountColumn* ChunkCounts, FTableDrainCountColumn* DrainCounts)
				{
					const uint32 MirroredTableCount = Context.GetRowCount();
					for (uint32 Index = 0; Index < MirroredTableCount; ++Index)
					{
						UE::Mass::Debug::FArchetypeStats ArchetypeStats;
#if WITH_MASSENTITY_DEBUG
						// Read from worker threads, which is safe as the table list doesn't change during processing. Mass only
						// creates variants when it applies composition changes outside of processing, and Register ensures declared
						// tables are registered outside of it as well.
						const FTableInfo& TableInfo = Tables[ConvertTableHandleToIndex(TableHandles->Table)];
						FMassDebugger::GetArchetypeEntityStats(TableInfo.Archetype, ArchetypeStats);
#endif // WITH_MASSENTITY_DEBUG
						RowCounts->RowCount = ArchetypeStats.EntitiesCount;
						RowCounts->PeakRowCount = ArchetypeStats.PeakEntitiesCount;

						ChunkCounts->ChunkCount = ArchetypeStats.ChunksCount;
						ChunkCounts->PeakChunkCount = ArchetypeStats.PeakChunksCount;
						ChunkCounts->AllocatedChunkCount = ArchetypeStats.NonEmptyChunksCount;
						DrainCounts->DrainCount = ArchetypeStats.DrainCount;

						++TableHandles;
						++RowCounts;
						++ChunkCounts;
						++DrainCounts;
					}
				})
			.Compile());
	}

	void FTableManager::RegisterMemorySyncQuery()
	{
		using namespace UE::Editor::DataStorage::Queries;

		MemorySyncQuery = DataStorage.RegisterQuery(
			Select(
				TEXT("Sync table memory"),
				FProcessor(EQueryTickPhase::FrameEnd,
					DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
					.SetExecutionMode(EExecutionMode::ThreadedChunks),
				[this](IQueryContext& Context, const FTableHandleColumn* TableHandles, FTableMemoryColumn* Memory)
				{
					uint64 ChunkTotalMemory = 0;
					uint64 ChunkBookkeepingMemory = 0;
					uint64 ChunkWastedMemory = 0;
					const uint32 TrackedTableCount = Context.GetRowCount();
					for (uint32 Index = 0; Index < TrackedTableCount; ++Index)
					{
						UE::Mass::Debug::FArchetypeStats ArchetypeStats;
#if WITH_MASSENTITY_DEBUG
						// Read from worker threads, which is safe as the table list doesn't change during processing. Mass only
						// creates variants when it applies composition changes outside of processing, and Register ensures declared
						// tables are registered outside of it as well.
						const FTableInfo& TableInfo = Tables[ConvertTableHandleToIndex(TableHandles->Table)];
						FMassDebugger::GetArchetypeEntityStats(TableInfo.Archetype, ArchetypeStats);
#endif // WITH_MASSENTITY_DEBUG

						// Chunks that released their buffer again are still tracked, so only the non-empty ones cost memory.
						const SIZE_T ChunkMemoryTotal = ArchetypeStats.ChunkMemorySize * ArchetypeStats.NonEmptyChunksCount;
						Memory->TotalSize = static_cast<int64>(ArchetypeStats.AllocatedSize);
						Memory->ChunkMemoryTotal = static_cast<int64>(ChunkMemoryTotal);
						Memory->WastedSize = static_cast<int64>(ArchetypeStats.WastedEntityMemory);
						Memory->OverheadSize = static_cast<int64>(ArchetypeStats.BookkeepingSize);
						Memory->Occupancy = ChunkMemoryTotal > 0
							? static_cast<float>(ChunkMemoryTotal - ArchetypeStats.WastedEntityMemory) /
								static_cast<float>(ChunkMemoryTotal)
							: 0.0f;
						ChunkTotalMemory += ArchetypeStats.AllocatedSize;
						ChunkBookkeepingMemory += ArchetypeStats.BookkeepingSize;
						ChunkWastedMemory += ArchetypeStats.WastedEntityMemory;

						++TableHandles;
						++Memory;
					}

					// One add per chunk rather than per table, as the chunks run in parallel and the total is only read once
					// a whole pass has finished.
					SyncedTotalMemory.fetch_add(ChunkTotalMemory, std::memory_order_relaxed);
					SyncedMassBookkeepingMemory.fetch_add(ChunkBookkeepingMemory, std::memory_order_relaxed);
					SyncedWastedMemory.fetch_add(ChunkWastedMemory, std::memory_order_relaxed);
				})
			.Compile());
	}

	void FTableManager::UnregisterSyncQueries()
	{
		if (CountSyncQuery != InvalidQueryHandle)
		{
			DataStorage.UnregisterQuery(CountSyncQuery);
			CountSyncQuery = InvalidQueryHandle;
		}
		if (MemorySyncQuery != InvalidQueryHandle)
		{
			DataStorage.UnregisterQuery(MemorySyncQuery);
			MemorySyncQuery = InvalidQueryHandle;
		}
		// Dropped rather than carried over, as a later pass has no use for what an earlier set of options counted.
		SyncedTotalMemory.store(0, std::memory_order_relaxed);
		SyncedMassBookkeepingMemory.store(0, std::memory_order_relaxed);
		SyncedWastedMemory.store(0, std::memory_order_relaxed);
	}

	void FTableManager::CreateStatGroup()
	{
		static const FText StatsGroupDescription = LOCTEXT("StatsGroup", "Statistics about the tables held by the data storage.");
		StatRows.Group = DataStorage.FindOrAddStatGroup(TableStatsGroupName, StatsGroupDescription);
	}

	void FTableManager::RemoveStats()
	{
		// The sets are removed first, as the statistics in them are no longer below the group if its row was removed directly.
		RemoveCountStats();
		RemoveMemoryStats();
		DataStorage.RemoveStatGroup(TableStatsGroupName);
		StatRows = FStatRows();
	}

	void FTableManager::CreateCountStats()
	{
		using namespace Private;

		static const FStatDefinition TableCountStat
		{
			FName("Table count"),
			LOCTEXT("TableCount", "The total number of tables, including the ones the data storage generates itself.")
		};
		static const FStatDefinition RowCountStat
		{
			FName("Row count"),
			LOCTEXT("RowCount", "The total number of rows, both the ones in a table and the reserved ones.")
		};
		static const FStatDefinition AssignedRowCountStat
		{
			FName("Assigned"),
			LOCTEXT("AssignedRowCount", "Rows that have a table assigned to them.")
		};
		static const FStatDefinition ReservedRowCountStat
		{
			FName("Reserved"),
			LOCTEXT("ReservedRowCount", "Rows that were reserved but don't have a table assigned to them yet.")
		};
		static const FStatDefinition TableCountPerTypeStats[FStatRows::TableTypeCount] =
		{
			{}, // Fills the unused ETableType::Invalid slot.
			{ FName("Declared"), LOCTEXT("DeclaredTableCount", "Tables declared by a system.") },
			{ FName("Derivative"), LOCTEXT("DerivativeTableCount", "Tables declared with another table as their template.") },
			{ FName("Variant"), LOCTEXT("VariantTableCount", "Tables generated when rows gain or lose columns.") },
			{ FName("Relation"), LOCTEXT("RelationTableCount", "Tables generated to track a relation between rows.") }
		};

		StatRows.TableCount = DataStorage.AddStat(StatRows.Group, TableCountStat.Name, TableCountStat.Description, FStatCountColumn{});
		StatRows.RowCount = DataStorage.AddStat(StatRows.Group, RowCountStat.Name, RowCountStat.Description, FStatCountColumn{});
		StatRows.AssignedRowCount =
			DataStorage.AddStat(StatRows.RowCount, AssignedRowCountStat.Name, AssignedRowCountStat.Description, FStatCountColumn{});
		StatRows.ReservedRowCount =
			DataStorage.AddStat(StatRows.RowCount, ReservedRowCountStat.Name, ReservedRowCountStat.Description, FStatCountColumn{});
		for (int32 Type = FirstTableTypeIndex; Type < FStatRows::TableTypeCount; ++Type)
		{
			const FStatDefinition& Definition = TableCountPerTypeStats[Type];
			StatRows.TableCountPerType[Type] =
				DataStorage.AddStat(StatRows.TableCount, Definition.Name, Definition.Description, FStatCountColumn{});
		}
	}

	void FTableManager::RemoveCountStats()
	{
		// Every statistic is removed by its own handle rather than through the hierarchy, as a statistic whose parent row was removed
		// directly is no longer below it. Removing a statistic that's already gone does nothing.
		for (RowHandle& TableCountForType : StatRows.TableCountPerType)
		{
			DataStorage.RemoveStat(TableCountForType);
			TableCountForType = InvalidRowHandle;
		}
		DataStorage.RemoveStat(StatRows.TableCount);
		DataStorage.RemoveStat(StatRows.AssignedRowCount);
		DataStorage.RemoveStat(StatRows.ReservedRowCount);
		DataStorage.RemoveStat(StatRows.RowCount);
		StatRows.TableCount = InvalidRowHandle;
		StatRows.RowCount = InvalidRowHandle;
		StatRows.AssignedRowCount = InvalidRowHandle;
		StatRows.ReservedRowCount = InvalidRowHandle;
	}

	void FTableManager::CreateMemoryStats()
	{
		using namespace Private;

		static const FStatDefinition MemoryStat
		{
			FName("Memory"),
			LOCTEXT("Memory",
				"The memory held by the data storage, being the chunks every table has allocated, the bookkeeping of the tables and the "
				"handles of the rows.")
		};
		static const FStatDefinition RowMemoryStat
		{
			FName("In use"),
			LOCTEXT("InUseMemory", "Memory used to store data for rows.")
		};
		static const FStatDefinition UnusedChunkMemoryStat
		{
			FName("Unused"),
			LOCTEXT("UnusedMemory", "Memory allocated in chunks that holds no row data.")
		};
		static const FStatDefinition MassBookkeepingMemoryStat
		{
			FName("Bookkeeping Mass"),
			LOCTEXT("MassBookkeepingMemory",
				"Memory Mass spends on managing the rows of the tables rather than storing them, which is all an empty table costs.")
		};
		static const FStatDefinition TedsBookkeepingMemoryStat
		{
			FName("Bookkeeping TEDS"),
			LOCTEXT("TedsBookkeepingMemory",
				"Memory the data storage spends on keeping track of the tables, such as their names, variants and foreign keys.")
		};
		static const FStatDefinition RowHandleMemoryStat
		{
			FName("Row handles"),
			LOCTEXT("RowHandleMemory",
				"The memory held to give rows their handle, covering rows in tables, reserved rows and handles kept ready for new rows.")
		};
		static const FStatDefinition AssignedRowHandleMemoryStat
		{
			FName("Assigned rows"),
			LOCTEXT("AssignedRowHandleMemory", "Memory for the handles of rows that are in a table.")
		};
		static const FStatDefinition ReservedRowHandleMemoryStat
		{
			FName("Reserved rows"),
			LOCTEXT("ReservedRowHandleMemory", "Memory for the handles of rows that were reserved but aren't in a table yet.")
		};
		static const FStatDefinition FreeRowHandleMemoryStat
		{
			FName("Free"),
			LOCTEXT("FreeRowHandleMemory",
				"Memory for handles that aren't given to a row, either allocated ahead of time or kept for reuse after their row was "
				"removed.")
		};
		static const FStatDefinition RowHandleBookkeepingMemoryStat
		{
			FName("Bookkeeping"),
			LOCTEXT("RowHandleBookkeepingMemory", "Memory spent on keeping track of the handles rather than holding them.")
		};

		StatRows.Memory = DataStorage.AddStat(StatRows.Group, MemoryStat.Name, MemoryStat.Description, FStatMemoryColumn{});
		StatRows.RowMemory = DataStorage.AddStat(StatRows.Memory, RowMemoryStat.Name, RowMemoryStat.Description, FStatMemoryColumn{});
		StatRows.UnusedChunkMemory =
			DataStorage.AddStat(StatRows.Memory, UnusedChunkMemoryStat.Name, UnusedChunkMemoryStat.Description, FStatMemoryColumn{});
		StatRows.MassBookkeepingMemory = DataStorage.AddStat(
			StatRows.Memory, MassBookkeepingMemoryStat.Name, MassBookkeepingMemoryStat.Description, FStatMemoryColumn{});
		StatRows.TedsBookkeepingMemory = DataStorage.AddStat(
			StatRows.Memory, TedsBookkeepingMemoryStat.Name, TedsBookkeepingMemoryStat.Description, FStatMemoryColumn{});
		StatRows.RowHandleMemory =
			DataStorage.AddStat(StatRows.Memory, RowHandleMemoryStat.Name, RowHandleMemoryStat.Description, FStatMemoryColumn{});
		StatRows.AssignedRowHandleMemory = DataStorage.AddStat(
			StatRows.RowHandleMemory, AssignedRowHandleMemoryStat.Name, AssignedRowHandleMemoryStat.Description, FStatMemoryColumn{});
		StatRows.ReservedRowHandleMemory = DataStorage.AddStat(
			StatRows.RowHandleMemory, ReservedRowHandleMemoryStat.Name, ReservedRowHandleMemoryStat.Description, FStatMemoryColumn{});
		StatRows.FreeRowHandleMemory = DataStorage.AddStat(
			StatRows.RowHandleMemory, FreeRowHandleMemoryStat.Name, FreeRowHandleMemoryStat.Description, FStatMemoryColumn{});
		StatRows.RowHandleBookkeepingMemory = DataStorage.AddStat(StatRows.RowHandleMemory, RowHandleBookkeepingMemoryStat.Name,
			RowHandleBookkeepingMemoryStat.Description, FStatMemoryColumn{});
	}

	void FTableManager::RemoveMemoryStats()
	{
		// Every statistic is removed by its own handle rather than through the hierarchy, as a statistic whose parent row was removed
		// directly is no longer below it. Removing a statistic that's already gone does nothing.
		DataStorage.RemoveStat(StatRows.RowMemory);
		DataStorage.RemoveStat(StatRows.UnusedChunkMemory);
		DataStorage.RemoveStat(StatRows.MassBookkeepingMemory);
		DataStorage.RemoveStat(StatRows.TedsBookkeepingMemory);
		DataStorage.RemoveStat(StatRows.Memory);
		DataStorage.RemoveStat(StatRows.AssignedRowHandleMemory);
		DataStorage.RemoveStat(StatRows.ReservedRowHandleMemory);
		DataStorage.RemoveStat(StatRows.FreeRowHandleMemory);
		DataStorage.RemoveStat(StatRows.RowHandleBookkeepingMemory);
		DataStorage.RemoveStat(StatRows.RowHandleMemory);
		StatRows.Memory = InvalidRowHandle;
		StatRows.RowMemory = InvalidRowHandle;
		StatRows.UnusedChunkMemory = InvalidRowHandle;
		StatRows.MassBookkeepingMemory = InvalidRowHandle;
		StatRows.TedsBookkeepingMemory = InvalidRowHandle;
		StatRows.RowHandleMemory = InvalidRowHandle;
		StatRows.AssignedRowHandleMemory = InvalidRowHandle;
		StatRows.ReservedRowHandleMemory = InvalidRowHandle;
		StatRows.FreeRowHandleMemory = InvalidRowHandle;
		StatRows.RowHandleBookkeepingMemory = InvalidRowHandle;
	}

	void FTableManager::ForgetRemovedStats()
	{
		// Removing a statistic that's already gone does nothing, so whatever is left of an incomplete set can be removed as a whole.
		if (StatRows.Group != InvalidRowHandle && !DataStorage.IsRowAssigned(StatRows.Group))
		{
			RemoveStats();
		}

		if (StatRows.TableCount != InvalidRowHandle)
		{
			bool bIsComplete = DataStorage.IsRowAssigned(StatRows.TableCount)
				&& DataStorage.IsRowAssigned(StatRows.RowCount)
				&& DataStorage.IsRowAssigned(StatRows.AssignedRowCount)
				&& DataStorage.IsRowAssigned(StatRows.ReservedRowCount);
			for (int32 Type = FirstTableTypeIndex; Type < FStatRows::TableTypeCount; ++Type)
			{
				bIsComplete = bIsComplete && DataStorage.IsRowAssigned(StatRows.TableCountPerType[Type]);
			}
			if (!bIsComplete)
			{
				RemoveCountStats();
			}
		}

		if (StatRows.Memory != InvalidRowHandle)
		{
			const bool bIsComplete = DataStorage.IsRowAssigned(StatRows.Memory)
				&& DataStorage.IsRowAssigned(StatRows.RowMemory)
				&& DataStorage.IsRowAssigned(StatRows.UnusedChunkMemory)
				&& DataStorage.IsRowAssigned(StatRows.MassBookkeepingMemory)
				&& DataStorage.IsRowAssigned(StatRows.TedsBookkeepingMemory)
				&& DataStorage.IsRowAssigned(StatRows.RowHandleMemory)
				&& DataStorage.IsRowAssigned(StatRows.AssignedRowHandleMemory)
				&& DataStorage.IsRowAssigned(StatRows.ReservedRowHandleMemory)
				&& DataStorage.IsRowAssigned(StatRows.FreeRowHandleMemory)
				&& DataStorage.IsRowAssigned(StatRows.RowHandleBookkeepingMemory);
			if (!bIsComplete)
			{
				RemoveMemoryStats();
			}
		}
	}

	void FTableManager::UpdateStats(FTimespan TimeAllowance)
	{
		const double EndTime = FPlatformTime::Seconds() + TimeAllowance.GetTotalSeconds();
		// Resumes at the step the previous run stopped before. The time is checked after each step so every run makes progress, and a
		// run ends after one full cycle so steps with nothing new to do aren't repeated.
		const EStatsStep FirstStep = NextStatsStep;
		do
		{
			RunStatsStep(NextStatsStep);
			NextStatsStep = static_cast<EStatsStep>((static_cast<int32>(NextStatsStep) + 1) % static_cast<int32>(EStatsStep::Count));
			StatsStepsUntilSynced = FMath::Max(StatsStepsUntilSynced - 1, 0);
		}
		while (NextStatsStep != FirstStep && FPlatformTime::Seconds() < EndTime);

		UpdateStatsActivity();
	}

	void FTableManager::RunStatsStep(EStatsStep Step)
	{
		// Every step looks at the options as they are now, as the info rows can be rebuilt between two runs. Statistics are written
		// through a check, as they can be removed by something else between ForgetRemovedStats and the step writing to them.
		switch (Step)
		{
		case EStatsStep::ForgetRemovedStats:
			ForgetRemovedStats();
			break;
		case EStatsStep::Group:
			if (HasTableInfoRows() && StatRows.Group == InvalidRowHandle)
			{
				CreateStatGroup();
			}
			else if (!HasTableInfoRows() && StatRows.Group != InvalidRowHandle)
			{
				RemoveStats();
			}
			break;
		case EStatsStep::CountStats:
			// Waits for the group, so the statistics always have it to hang off.
			if (bIsMirroringTables && StatRows.Group != InvalidRowHandle && StatRows.TableCount == InvalidRowHandle)
			{
				CreateCountStats();
			}
			else if (!bIsMirroringTables && StatRows.TableCount != InvalidRowHandle)
			{
				RemoveCountStats();
			}
			break;
		case EStatsStep::MemoryStats:
			// Waits for the group, so the statistics always have it to hang off.
			if (bIsTrackingTableMemory && StatRows.Group != InvalidRowHandle && StatRows.Memory == InvalidRowHandle)
			{
				CreateMemoryStats();
			}
			else if (!bIsTrackingTableMemory && StatRows.Memory != InvalidRowHandle)
			{
				RemoveMemoryStats();
			}
			break;
		case EStatsStep::TableCounts:
			if (bIsMirroringTables)
			{
				// Tables are only ever added, so only the ones registered since the last count have to be counted.
				const int32 TableCount = Tables.Num();
				for (int32 Table = CountedTableCount; Table < TableCount; ++Table)
				{
					++TableCountPerType[static_cast<int32>(Tables[Table].Type)];
				}
				CountedTableCount = TableCount;

				if (FStatCountColumn* TableCountStat = DataStorage.GetColumn<FStatCountColumn>(StatRows.TableCount))
				{
					TableCountStat->Count = TableCount;
				}
				for (int32 Type = FirstTableTypeIndex; Type < FStatRows::TableTypeCount; ++Type)
				{
					if (FStatCountColumn* TypeCountStat = DataStorage.GetColumn<FStatCountColumn>(StatRows.TableCountPerType[Type]))
					{
						TypeCountStat->Count = TableCountPerType[Type];
					}
				}
			}
			break;
		case EStatsStep::TedsBookkeepingMemory:
			if (bIsTrackingTableMemory)
			{
				RefreshRegistryAllocatedSize();
				TedsBookkeepingMemory = GetAllocatedSize();
				if (FStatMemoryColumn* BookkeepingStat = DataStorage.GetColumn<FStatMemoryColumn>(StatRows.TedsBookkeepingMemory))
				{
					BookkeepingStat->Bytes = TedsBookkeepingMemory;
				}
			}
			break;
		default:
			checkNoEntry();
			break;
		}
	}

	void FTableManager::WriteSyncedStats()
	{
		// The memory totals are taken even when there's no statistic to write them to, so each read covers a single pass of the memory
		// query. Statistics that UpdateStats hasn't created yet, or that something else removed, are skipped until it has caught up.
		// The storage is read once for both sets, so the row counts and the row handle memory describe the same moment.
		UE::Mass::Debug::FEntityStorageStats StorageStats;
#if WITH_MASSENTITY_DEBUG
		if (bIsMirroringTables || bIsTrackingTableMemory)
		{
			FMassDebugger::GetEntityStorageStats(MassEntityManager, StorageStats);
		}
#endif // WITH_MASSENTITY_DEBUG

		if (bIsMirroringTables)
		{
			const TPair<RowHandle, int64> CountStats[] =
			{
				{ StatRows.RowCount, StorageStats.EntitiesCount },
				{ StatRows.AssignedRowCount, StorageStats.CreatedEntitiesCount },
				{ StatRows.ReservedRowCount, StorageStats.ReservedEntitiesCount }
			};
			for (const TPair<RowHandle, int64>& CountStat : CountStats)
			{
				if (FStatCountColumn* Column = DataStorage.GetColumn<FStatCountColumn>(CountStat.Key))
				{
					Column->Count = CountStat.Value;
				}
			}
		}

		if (bIsTrackingTableMemory)
		{
			const uint64 TotalMemory = SyncedTotalMemory.exchange(0, std::memory_order_relaxed);
			const uint64 MassBookkeepingMemory = SyncedMassBookkeepingMemory.exchange(0, std::memory_order_relaxed);
			const uint64 WastedMemory = SyncedWastedMemory.exchange(0, std::memory_order_relaxed);
			const TPair<RowHandle, uint64> MemoryStats[] =
			{
				// The bookkeeping of the data storage itself is refreshed by UpdateStats, so the last value it found is added here.
				{ StatRows.Memory, TotalMemory + TedsBookkeepingMemory + StorageStats.AllocatedSize },
				{ StatRows.RowMemory, TotalMemory - MassBookkeepingMemory - WastedMemory },
				{ StatRows.UnusedChunkMemory, WastedMemory },
				{ StatRows.MassBookkeepingMemory, MassBookkeepingMemory },
				{ StatRows.RowHandleMemory, StorageStats.AllocatedSize },
				{ StatRows.AssignedRowHandleMemory, static_cast<uint64>(StorageStats.CreatedEntitiesCount) * StorageStats.BytesPerEntity },
				{ StatRows.ReservedRowHandleMemory, static_cast<uint64>(StorageStats.ReservedEntitiesCount) * StorageStats.BytesPerEntity },
				{ StatRows.FreeRowHandleMemory, static_cast<uint64>(StorageStats.FreeSlotsCount) * StorageStats.BytesPerEntity },
				{ StatRows.RowHandleBookkeepingMemory, StorageStats.BookkeepingSize }
			};
			for (const TPair<RowHandle, uint64>& MemoryStat : MemoryStats)
			{
				if (FStatMemoryColumn* Column = DataStorage.GetColumn<FStatMemoryColumn>(MemoryStat.Key))
				{
					Column->Bytes = MemoryStat.Value;
				}
			}
		}
	}

	void FTableManager::RefreshRegistryAllocatedSize()
	{
		RegistryAllocatedSize = Tables.GetAllocatedSize()
			+ NameLookup.GetAllocatedSize()
			+ MassLookup.GetAllocatedSize()
			+ PendingTableInfoRows.GetAllocatedSize()
			+ InProgressTableInfoRows.GetAllocatedSize();
	}

	void FTableManager::UpdateTableInfoRowsActivity()
	{
		if (HasTableInfoRows() && !PendingTableInfoRows.IsEmpty())
		{
			// Added again if something other than this manager removed it.
			if (TableInfoRowsActivity == InvalidRowHandle || !DataStorage.IsRowAssigned(TableInfoRowsActivity))
			{
				static const FText Description = LOCTEXT("TableInfoRowsActivity", "Mirroring tables");
				TableInfoRowsActivity = AddActivity(Description, true);
			}
			if (FActivityProgressColumn* Progress = DataStorage.GetColumn<FActivityProgressColumn>(TableInfoRowsActivity))
			{
				Progress->Completed = WrittenTableInfoRowCount;
				// The pending list holds duplicates until it's worked through, so the total is an estimate that settles over time.
				Progress->Total = WrittenTableInfoRowCount + PendingTableInfoRows.Num();
			}
		}
		else
		{
			RemoveActivity(TableInfoRowsActivity);
			WrittenTableInfoRowCount = 0;
		}
	}

	void FTableManager::UpdateStatsActivity()
	{
		if (StatsStepsUntilSynced > 0)
		{
			// Added again if something other than this manager removed it.
			if (StatsActivity == InvalidRowHandle || !DataStorage.IsRowAssigned(StatsActivity))
			{
				static const FText Description = LOCTEXT("StatsActivity", "Updating table statistics");
				StatsActivity = AddActivity(Description, false);
			}
		}
		else
		{
			RemoveActivity(StatsActivity);
		}
	}

	RowHandle FTableManager::AddActivity(const FText& Description, bool bWithProgress)
	{
		RowHandle Row = InvalidRowHandle;
		const TableHandle ActivityTable = Find(DebugActivityTableName);
		if (IsTableValid(ActivityTable))
		{
			Row = DataStorage.AddRow(ActivityTable);
			if (FTypedElementLabelColumn* Label = DataStorage.GetColumn<FTypedElementLabelColumn>(Row))
			{
				Label->Label = Description.ToString();
			}
			if (bWithProgress)
			{
				DataStorage.ChangeColumns(Row).AddZeroed<FActivityProgressColumn>().Commit();
			}
		}
		return Row;
	}

	void FTableManager::RemoveActivity(RowHandle& Activity)
	{
		if (Activity != InvalidRowHandle)
		{
			// Removing a row that's already gone does nothing.
			DataStorage.BatchRemoveRows(TConstArrayView<RowHandle>(&Activity, 1));
			Activity = InvalidRowHandle;
		}
	}

	int32 FTableManager::ConvertTableHandleToIndex(const TableHandle InTableHandle) const
	{
		checkf(
			InTableHandle != InvalidTableHandle &&
			(InTableHandle <= static_cast<TableHandle>(std::numeric_limits<int32>::max()) && 
			InTableHandle >= 0),
			TEXT("Invalid editor data storage table handle: %" PRIu64 "."), InTableHandle);
		return static_cast<int32>(InTableHandle);
	}

	int32 FTableManager::GetTableChunkSize(const FName& TableName) const
	{
		const UEditorDataStorageSettings* Settings = GetDefault<UEditorDataStorageSettings>();
		const EChunkMemorySize* TableSpecificSize = Settings->TableSpecificChunkMemorySize.Find(TableName);
		return TableSpecificSize
			? static_cast<int32>(*TableSpecificSize)
			: static_cast<int32>(Settings->ChunkMemorySize);
	}

	void FTableManager::RemoveTableIdTag(FMassArchetypeCompositionDescriptor& Composition)
	{
		FMassElementBitSet& Columns = Composition.GetElementsBitSet();
		Columns.ExportTypes([&Columns](const UScriptStruct* TagType)
			{
				if (TagType->IsChildOf(FTableIdDynamicTag::StaticStruct()))
				{
					Columns.Remove(TagType);
					return false;
				}
				return true;
			});
	}
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE
