// Copyright Epic Games, Inc. All Rights Reserved.

#include "TypedElementDatabaseCommandBuffer.h"
#include "Queries/QueryContextCapabilities/ColumnManagement.h"
#include "Queries/QueryContextCapabilities/ColumnOperations.h"

#include "HAL/UnrealMemory.h"
#include "Mass/EntityManager.h"
#include "TypedElementDatabaseEnvironment.h"
#include "TypedElementDataStorageSharedColumn.h"

namespace UE::Editor::DataStorage::Legacy
{
	//
	// Commands section
	//

	FCommandBuffer::FCommandBuffer(FEnvironment& InEnvironment)
		: Environment(InEnvironment)
	{
	}

	void* FCommandBuffer::GetQueuedDataColumn(RowHandle Row, const UScriptStruct* ColumnType)
	{
		checkf(UE::Mass::IsA<FMassFragment>(ColumnType),
			TEXT("Trying to get the column '%s' which isn't a data column."), *ColumnType->GetName());

		const FPendingColumn* Stored = PendingColumns.Find(PendingColumnMappingKey(Row, ColumnType));
		if (Stored == nullptr)
		{
			return nullptr;
		}
		if (Stored->Data != nullptr && !Stored->bShared)
		{
			return Stored->Data;
		}

		// No value of its own yet, so start from the shared one when there is one. Frequent hits here mean a lot of
		// AddColumn followed by GetColumn calls, which AddorGetColumn does more efficiently.
		void* const SharedData = Stored->bShared ? Stored->Data : nullptr;
		// Called for a shared value as well, since the queued command writes that one value to every row it covers, so
		// this row needs a command of its own to carry what's written here.
		void* Result = Queue_AddDataColumnCommandUnitialized(Row, ColumnType,
			[](const UScriptStruct& ColumnType, void* Destination, void* Source)
			{
				// CopyScriptStruct copy-assigns anything that isn't plain-old-data, so the destination needs a live object first.
				if (!(ColumnType.StructFlags & STRUCT_IsPlainOldData))
				{
					ColumnType.InitializeStruct(Destination);
				}
				ColumnType.CopyScriptStruct(Destination, Source);
			});

		// Initialize here else members with non-trivial constructors (e.g. FText) are invalid and later copied over the live column.
		ColumnType->InitializeStruct(Result);
		if (SharedData != nullptr)
		{
			ColumnType->CopyScriptStruct(Result, SharedData);
		}

		return Result;
	}

	bool FCommandBuffer::HasColumn(RowHandle Row, const UScriptStruct* ColumnType) const
	{
		return PendingColumns.Contains(PendingColumnMappingKey(Row, ColumnType));
	}

	void FCommandBuffer::ListColumns(RowHandle Row, ColumnListCallbackRef Callback) const
	{
		for (const TPair<PendingColumnMappingKey, FPendingColumn>& Column : PendingColumns)
		{
			if (Column.Key.Key == Row)
			{
				if (const UScriptStruct* ColumnType = Column.Key.Value.Get())
				{
					Callback(*ColumnType);
				}
			}
		}
	}

	void FCommandBuffer::ListColumns(RowHandle Row, ColumnListWithDataCallbackRef Callback)
	{
		for (const TPair<PendingColumnMappingKey, FPendingColumn>& Column : PendingColumns)
		{
			if (Column.Key.Key == Row)
			{
				if (const UScriptStruct* ColumnType = Column.Key.Value.Get())
				{
					Callback(Column.Value.Data, *ColumnType);
				}
			}
		}
	}

	//
	// Queue section
	//

	void FCommandBuffer::Queue_AddColumnCommand(RowHandle Row, const UScriptStruct* ColumnType)
	{
		FMassElementBitSet Elements;
		Elements.Add(ColumnType);
		Queue_AddColumnsCommand(Row, MoveTemp(Elements));
	}

	void* FCommandBuffer::Queue_AddDataColumnCommandUnitialized(
		RowHandle Row, const UScriptStruct* ColumnType, ColumnCopyOrMoveCallback Relocator)
	{
		checkf(UE::Mass::IsA<FMassFragment>(ColumnType),
			TEXT("Trying to queue a data column creation for '%s' which isn't a data column."), *ColumnType->GetName());

		PendingColumnMappingKey Key(Row, ColumnType);
		// A shared value belongs to every row it was queued for, so this row still needs storage of its own.
		if (FPendingColumn* Stored = PendingColumns.Find(Key);
			Stored == nullptr || Stored->Data == nullptr || Stored->bShared)
		{
			// Initialize to zero to replicate the default from Mass.
			void* Data = Environment.GetScratchBuffer().EmplaceStructZeroed(*ColumnType);
			PendingColumns.Add(Key, FPendingColumn{ .Data = Data });
			AddCommand(FAddDataColumnCommand
				{
					.Row = Row,
					.ColumnType = ColumnType,
					.Relocator = Relocator,
					.Data = Data
				});
			return Data;
		}
		else
		{
			return Stored->Data;
		}
	}

	void FCommandBuffer::Queue_AddColumnsCommand(RowHandle Row, FMassElementBitSet ElementsToAdd)
	{
		ElementsToAdd.ExportTypes([this, Row](const UScriptStruct* ColumnType)
		{
			PendingColumns.FindOrAdd(PendingColumnMappingKey(Row, ColumnType));
			return true;
		});

		FAddColumnsCommand Cmd;
		Cmd.Row = Row;
		Cmd.ElementsToAdd = MoveTemp(ElementsToAdd);
		AddCommand(MoveTemp(Cmd));
	}

	void FCommandBuffer::Queue_AddColumnsWithDataCommand(RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumns, FMassElementBitSet ZeroInitializedElements)
	{
		TArrayView<FColumnCreationInfo> ScratchColumns =
			Queries::CopyDataColumnsToScratch(Environment.GetScratchBuffer(), DataColumns);
		for (const FColumnCreationInfo& ScratchInfo : ScratchColumns)
		{
			// Overwrites, unlike the columns without data below, so a value always beats the absence of one.
			PendingColumns.Add(PendingColumnMappingKey(Row, ScratchInfo.ColumnType),
				FPendingColumn{ .Data = ScratchInfo.ColumnData });
		}

		FAddRemoveColumnsWithDataCommand Cmd;
		TArrayView<RowHandle> ScratchSingleRow = Queries::CopyRowHandlesToScratch(
			Environment.GetScratchBuffer(), FRowHandleArrayView(&Row, 1, FRowHandleArrayView::EFlags::IsUnique));
		Cmd.Rows = FRowHandleArrayView(ScratchSingleRow, FRowHandleArrayView::EFlags::IsUnique);
		Cmd.DataColumnsToAdd = ScratchColumns;
		Cmd.ZeroInitializedElements = MoveTemp(ZeroInitializedElements);

		Cmd.ZeroInitializedElements.ExportTypes([this, Row](const UScriptStruct* ColumnType)
		{
			PendingColumns.FindOrAdd(PendingColumnMappingKey(Row, ColumnType));
			return true;
		});

		AddCommand(MoveTemp(Cmd));
	}

	void FCommandBuffer::Queue_AddColumnsWithDataCommand(FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumns, FMassElementBitSet ZeroInitializedElements)
	{
		if (Rows.IsEmpty() || (DataColumns.IsEmpty() && ZeroInitializedElements.IsEmpty()))
		{
			return;
		}

		FAddRemoveColumnsWithDataCommand Cmd;
		TArrayView<RowHandle> ScratchRows = Queries::CopyRowHandlesToScratch(Environment.GetScratchBuffer(), Rows);
		Cmd.Rows = FRowHandleArrayView(ScratchRows, FRowHandleArrayView::EFlags::None);
		Cmd.DataColumnsToAdd = Queries::CopyDataColumnsToScratch(Environment.GetScratchBuffer(), DataColumns);
		Cmd.ZeroInitializedElements = MoveTemp(ZeroInitializedElements);

		for (RowHandle Row : Cmd.Rows)
		{
			for (const FColumnCreationInfo& ScratchInfo : Cmd.DataColumnsToAdd)
			{
				// One value for every row in the batch, so it can't be handed out for writing to just one of them.
				PendingColumns.Add(PendingColumnMappingKey(Row, ScratchInfo.ColumnType),
					FPendingColumn{ .Data = ScratchInfo.ColumnData, .bShared = true });
			}
			Cmd.ZeroInitializedElements.ExportTypes([this, Row](const UScriptStruct* ColumnType)
			{
				PendingColumns.FindOrAdd(PendingColumnMappingKey(Row, ColumnType));
				return true;
			});
		}

		AddCommand(MoveTemp(Cmd));
	}

	void FCommandBuffer::Queue_AddRemoveColumnsWithDataCommand(FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumns, FMassElementBitSet ZeroInitializedElements,
		FMassElementBitSet ElementsToRemove)
	{
		if (Rows.IsEmpty())
		{
			return;
		}

		FAddRemoveColumnsWithDataCommand Cmd;
		TArrayView<RowHandle> ScratchRows = Queries::CopyRowHandlesToScratch(Environment.GetScratchBuffer(), Rows);
		Cmd.Rows = FRowHandleArrayView(ScratchRows, FRowHandleArrayView::EFlags::None);
		Cmd.DataColumnsToAdd = Queries::CopyDataColumnsToScratch(Environment.GetScratchBuffer(), DataColumns);
		Cmd.ZeroInitializedElements = MoveTemp(ZeroInitializedElements);
		Cmd.ElementsToRemove = MoveTemp(ElementsToRemove);

		for (RowHandle Row : Cmd.Rows)
		{
			for (const FColumnCreationInfo& ScratchInfo : Cmd.DataColumnsToAdd)
			{
				// One value for every row in the batch, so it can't be handed out for writing to just one of them.
				PendingColumns.Add(PendingColumnMappingKey(Row, ScratchInfo.ColumnType),
					FPendingColumn{ .Data = ScratchInfo.ColumnData, .bShared = true });
			}
			Cmd.ZeroInitializedElements.ExportTypes([this, Row](const UScriptStruct* ColumnType)
			{
				PendingColumns.FindOrAdd(PendingColumnMappingKey(Row, ColumnType));
				return true;
			});
			Cmd.ElementsToRemove.ExportTypes([this, Row](const UScriptStruct* ColumnType)
			{
				PendingColumns.Remove(PendingColumnMappingKey(Row, ColumnType));
				return true;
			});
		}

		AddCommand(MoveTemp(Cmd));
	}

	void FCommandBuffer::Queue_RemoveColumnCommand(RowHandle Row, const UScriptStruct* ColumnType)
	{
		FMassElementBitSet Elements;
		Elements.Add(ColumnType);
		Queue_RemoveColumnsCommand(Row, MoveTemp(Elements));
	}

	void FCommandBuffer::Queue_RemoveColumnsCommand(RowHandle Row, FMassElementBitSet ElementsToRemove)
	{
		ElementsToRemove.ExportTypes([this, Row](const UScriptStruct* ColumnType)
		{
			PendingColumns.Remove(PendingColumnMappingKey(Row, ColumnType));
			return true;
		});

		FRemoveColumnsCommand Cmd;
		Cmd.Row = Row;
		Cmd.ElementsToRemove = MoveTemp(ElementsToRemove);
		AddCommand(MoveTemp(Cmd));
	}

	void FCommandBuffer::Queue_AddRemoveColumnsCommand(TConstArrayView<RowHandle> Rows,
		FMassElementBitSet ColumnsToAdd, FMassElementBitSet ColumnsToRemove)
	{
		for (RowHandle Row : Rows)
		{
			auto AddColumn = [this, Row](const UScriptStruct* ColumnType)
				{
					PendingColumns.FindOrAdd(PendingColumnMappingKey(Row, ColumnType));
					return true;
				};
			ColumnsToAdd.ExportTypes(AddColumn);

			auto RemoveColumn = [this, Row](const UScriptStruct* ColumnType)
				{
					PendingColumns.Remove(PendingColumnMappingKey(Row, ColumnType));
					return true;
				};
			ColumnsToRemove.ExportTypes(RemoveColumn);
		}

		TArrayView<RowHandle> ScratchRows = Queries::CopyRowHandlesToScratch(Environment.GetScratchBuffer(),
			FRowHandleArrayView(Rows.GetData(), Rows.Num(), FRowHandleArrayView::EFlags::None));
		AddCommand(FAddRemoveColumnsCommand
			{
				.Rows = FRowHandleArrayView(ScratchRows, FRowHandleArrayView::EFlags::None),
				.ElementsToAdd = MoveTemp(ColumnsToAdd),
				.ElementsToRemove = MoveTemp(ColumnsToRemove)
			});
	}

	//
	// Execute section
	//

	bool FCommandBuffer::Execute_IsRowAvailable(const FMassEntityManager& MassEntityManager, RowHandle Row)
	{
		return MassEntityManager.IsEntityValid(FMassEntityHandle::FromNumber(Row));
	}

	bool FCommandBuffer::Execute_IsRowAssigned(const FMassEntityManager& MassEntityManager, RowHandle Row)
	{
		return MassEntityManager.IsEntityActive(FMassEntityHandle::FromNumber(Row));
	}

	void FCommandBuffer::Execute_AddColumnCommand(FMassEntityManager& MassEntityManager, RowHandle Row,
		const UScriptStruct* ColumnType)
	{
		if (ColumnType)
		{
			FMassElementBitSet Elements;
			Elements.Add(ColumnType);
			Queries::ExecuteAddColumns(MassEntityManager, Row, MoveTemp(Elements));
		}
	}

	void FCommandBuffer::Execute_AddDataColumnCommand(FMassEntityManager& MassEntityManager, RowHandle Row,
		const UScriptStruct* ColumnType, void* Data, ColumnCopyOrMoveCallback Relocator)
	{
		if (ColumnType && Execute_IsRowAssigned(MassEntityManager, Row))
		{
			checkf(UE::Mass::IsA<FMassFragment>(ColumnType),
				TEXT("Trying to create a data column for '%s' from a deferred command that isn't a data column."), *ColumnType->GetName());

			FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
			FStructView Column = MassEntityManager.GetFragmentDataStruct(Entity, ColumnType);
			// Only add if not already added to avoid asserts from Mass.
			if (!Column.IsValid())
			{
				MassEntityManager.AddFragmentToEntity(Entity, ColumnType,
					[Data, Relocator](void* Fragment, const UScriptStruct& FragmentType)
					{
						Queries::ConstructOverFragment(FragmentType, Relocator, Fragment, Data);
					});
			}
			else
			{
				Queries::ConstructOverFragment(*ColumnType, Relocator, Column.GetMemory(), Data);
			}
		}
	}

	void FCommandBuffer::Execute_AddSharedColumnCommand(FMassEntityManager& MassEntityManager, RowHandle Row,
		const FConstSharedStruct& SharedColumn)
	{
		if (SharedColumn.IsValid() && Execute_IsRowAssigned(MassEntityManager, Row))
		{
			FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
			MassEntityManager.AddConstSharedFragmentToEntity(Entity, SharedColumn);
		}
	}

	void FCommandBuffer::Execute_RemoveSharedColumnCommand(FMassEntityManager& MassEntityManager, RowHandle Row,
		const UScriptStruct& ColumnType)
	{
		if (ColumnType.IsChildOf(FTedsSharedColumn::StaticStruct()) && Execute_IsRowAssigned(MassEntityManager, Row))
		{
			FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
			MassEntityManager.RemoveConstSharedFragmentFromEntity(Entity, &ColumnType);
		}
	}

	void FCommandBuffer::Execute_RemoveColumnCommand(FMassEntityManager& MassEntityManager, RowHandle Row,
		const UScriptStruct* ColumnType)
	{
		if (ColumnType)
		{
			FMassElementBitSet Elements;
			Elements.Add(ColumnType);
			Queries::ExecuteRemoveColumns(MassEntityManager, Row, MoveTemp(Elements));
		}
	}

	void FCommandBuffer::ProcessCommands()
	{
		struct FProcessor
		{
			FMassEntityManager& EntityManager;
			void operator()(FAddDataColumnCommand&& Command)
			{
				Execute_AddDataColumnCommand(EntityManager, Command.Row, Command.ColumnType.Get(), Command.Data, Command.Relocator);
			}
			void operator()(FAddColumnsCommand&& Command)
			{
				Queries::ExecuteAddColumns(EntityManager, Command.Row, MoveTemp(Command.ElementsToAdd));
			}
			void operator()(FRemoveColumnsCommand&& Command)
			{
				Queries::ExecuteRemoveColumns(EntityManager, Command.Row, MoveTemp(Command.ElementsToRemove));
			}
			void operator()(FAddRemoveColumnsCommand&& Command)
			{
				Queries::ExecuteAddRemoveColumns(EntityManager,
					FRowHandleArrayView(Command.Rows.GetData(), Command.Rows.Num(), FRowHandleArrayView::EFlags::None),
					MoveTemp(Command.ElementsToAdd), MoveTemp(Command.ElementsToRemove));
			}
			void operator()(FAddRemoveColumnsWithDataCommand&& Command)
			{
				Queries::ExecuteAddRemoveColumnsWithData(EntityManager, Command.Rows, Command.DataColumnsToAdd,
					Command.ZeroInitializedElements, Command.ElementsToRemove, Queries::EDataColumnOwnership::MayConsume);
			}
		};

		FMassEntityManager& EntityManager = Environment.GetMassEntityManager();
		FProcessor Processor{ .EntityManager = EntityManager };
		TSharedRef<FMassObserverManager::FObserverLock> ObserverLock = EntityManager.GetOrMakeObserversLock();
		for (CommandData& Command : Commands)
		{
			Visit(Processor, MoveTemp(Command));
		}

		PendingColumns.Reset();
		Commands.Reset();
	}

	void FCommandBuffer::ClearCommands()
	{
		PendingColumns.Reset();
		Commands.Reset();
	}

	//
	// misc
	//

	template<typename T>
	void FCommandBuffer::AddCommand(T&& Args)
	{
		CommandData Command;
		Command.Emplace<T>(Forward<T>(Args));
		Commands.Add(MoveTemp(Command));
	}
} // namespace UE::Editor::DataStorage::Legacy
