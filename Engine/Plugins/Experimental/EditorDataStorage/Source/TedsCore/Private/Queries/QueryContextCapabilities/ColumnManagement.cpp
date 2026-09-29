// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/QueryContextCapabilities/ColumnManagement.h"

#include "Mass/Commands.h"
#include "Mass/ExecutionContext.h"
#include "Queries/DirectContextEnvironment.h"
#include "Queries/ProcessorContextEnvironment.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Queries/QueryContextCapabilities/ColumnOperations.h"
#include "TypedElementDatabase.h"
#include "TypedElementDatabaseCommandBuffer.h"
#include "TypedElementDatabaseEnvironment.h"

namespace UE::Editor::DataStorage::Queries
{
	//
	// FColumnManagementContextCapability: capability API
	//

	void FColumnManagementContextCapability::AddColumns(FDirectContextEnvironment& Environment, RowHandle Row,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, ZeroInitializedColumns);
		if (Elements.IsEmpty())
		{
			return;
		}

		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
		if (EntityManager.IsEntityActive(Entity))
		{
			ExecuteAddColumns(EntityManager, Row, MoveTemp(Elements));
		}
		else if (EntityManager.IsEntityValid(Entity))
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddColumnsCommand(Row, MoveTemp(Elements));
		}
	}

	void FColumnManagementContextCapability::AddColumns(FDirectContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumns)
	{
		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
		if (EntityManager.IsEntityActive(Entity))
		{
			ExecuteAddColumnsWithData(EntityManager, Row, DataColumns, {});
		}
		else if (EntityManager.IsEntityValid(Entity))
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddColumnsWithDataCommand(Row, DataColumns, {});
		}
	}

	void FColumnManagementContextCapability::AddColumns(FDirectContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumns, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, ZeroInitializedColumns);
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
		if (EntityManager.IsEntityActive(Entity))
		{
			ExecuteAddColumnsWithData(EntityManager, Row, DataColumns, MoveTemp(Elements));
		}
		else if (EntityManager.IsEntityValid(Entity))
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddColumnsWithDataCommand(
				Row, DataColumns, MoveTemp(Elements));
		}
	}

	void FColumnManagementContextCapability::AddColumns(FDirectContextEnvironment& Environment, FRowHandleArrayView Rows,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, ZeroInitializedColumns);
		if (Elements.IsEmpty())
		{
			return;
		}

		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		const FRowSplit Split(EntityManager, Rows);
		if (!Split.ActiveRows.IsEmpty())
		{
			ExecuteAddColumns(EntityManager, Split.GetActiveView(), Elements);
		}
		if (!Split.DeferredRows.IsEmpty())
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
				Split.DeferredRows, MoveTemp(Elements), {});
		}
	}

	void FColumnManagementContextCapability::AddColumns(FDirectContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumns)
	{
		// The overload this forwards to opens its own FActiveCallScope after the empty-input early-out. Opening
		// one here as well would flush on an empty call and nest a second scope on every other call.
		AddColumns(Environment, Rows, DataColumns, {});
	}

	void FColumnManagementContextCapability::AddColumns(FDirectContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumns, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		if (Rows.IsEmpty())
		{
			return;
		}

		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		FMassElementBitSet ZeroInitElements;
		ColumnsToBitSets(ZeroInitElements, ZeroInitializedColumns);

		const FRowSplit Split(EntityManager, Rows);
		const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
		const EDataColumnOwnership Ownership =
			bHasDeferredRows ? EDataColumnOwnership::SourceShared : EDataColumnOwnership::MayConsume;

		if (!Split.ActiveRows.IsEmpty())
		{
			if (!DataColumns.IsEmpty())
			{
				ExecuteAddColumnsWithData(EntityManager, Split.GetActiveView(), DataColumns,
					bHasDeferredRows ? ZeroInitElements : MoveTemp(ZeroInitElements), Ownership);
			}
			else if (!ZeroInitElements.IsEmpty())
			{
				ExecuteAddColumns(EntityManager, Split.GetActiveView(),
					bHasDeferredRows ? ZeroInitElements : MoveTemp(ZeroInitElements));
			}
		}
		if (bHasDeferredRows)
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddColumnsWithDataCommand(
				Split.GetDeferredView(), DataColumns, MoveTemp(ZeroInitElements));
		}
	}

	void FColumnManagementContextCapability::RemoveColumns(FDirectContextEnvironment& Environment, RowHandle Row,
		TConstArrayView<const UScriptStruct*> Columns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, Columns);
		if (Elements.IsEmpty())
		{
			return;
		}

		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
		if (EntityManager.IsEntityActive(Entity))
		{
			ExecuteRemoveColumns(EntityManager, Row, MoveTemp(Elements));
		}
		else if (EntityManager.IsEntityValid(Entity))
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_RemoveColumnsCommand(Row, MoveTemp(Elements));
		}
	}

	void FColumnManagementContextCapability::RemoveColumns(FDirectContextEnvironment& Environment, FRowHandleArrayView Rows,
		TConstArrayView<const UScriptStruct*> Columns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, Columns);
		if (Elements.IsEmpty())
		{
			return;
		}

		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		const FRowSplit Split(EntityManager, Rows);
		if (!Split.ActiveRows.IsEmpty())
		{
			ExecuteRemoveColumns(EntityManager, Split.GetActiveView(), Elements);
		}
		if (!Split.DeferredRows.IsEmpty())
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
				Split.DeferredRows, {}, MoveTemp(Elements));
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FDirectContextEnvironment& Environment, RowHandle Row,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FMassElementBitSet ElementsToAdd;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ElementsToAdd, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		if (ElementsToAdd.IsEmpty() && ElementsToRemove.IsEmpty())
		{
			return;
		}

		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
		if (EntityManager.IsEntityActive(Entity))
		{
			ExecuteAddRemoveColumns(EntityManager, Row, MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
		}
		else if (EntityManager.IsEntityValid(Entity))
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
				TConstArrayView<RowHandle>(&Row, 1), MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FDirectContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
		if (EntityManager.IsEntityActive(Entity))
		{
			ExecuteAddRemoveColumnsWithData(EntityManager, Row, DataColumnsToAdd, {}, MoveTemp(ElementsToRemove));
		}
		else if (EntityManager.IsEntityValid(Entity))
		{
			Legacy::FCommandBuffer& CommandBuffer = Environment.Environment->GetDirectDeferredCommands();
			CommandBuffer.Queue_AddColumnsWithDataCommand(Row, DataColumnsToAdd, {});
			if (!ElementsToRemove.IsEmpty())
			{
				CommandBuffer.Queue_RemoveColumnsCommand(Row, MoveTemp(ElementsToRemove));
			}
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FDirectContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd,
		TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		FMassElementBitSet ZeroInitElements;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ZeroInitElements, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
		if (EntityManager.IsEntityActive(Entity))
		{
			ExecuteAddRemoveColumnsWithData(EntityManager, Row, DataColumnsToAdd, MoveTemp(ZeroInitElements), MoveTemp(ElementsToRemove));
		}
		else if (EntityManager.IsEntityValid(Entity))
		{
			Legacy::FCommandBuffer& CommandBuffer = Environment.Environment->GetDirectDeferredCommands();
			CommandBuffer.Queue_AddColumnsWithDataCommand(Row, DataColumnsToAdd, MoveTemp(ZeroInitElements));
			if (!ElementsToRemove.IsEmpty())
			{
				CommandBuffer.Queue_RemoveColumnsCommand(Row, MoveTemp(ElementsToRemove));
			}
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FDirectContextEnvironment& Environment, FRowHandleArrayView Rows,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FMassElementBitSet ElementsToAdd;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ElementsToAdd, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		if (ElementsToAdd.IsEmpty() && ElementsToRemove.IsEmpty())
		{
			return;
		}

		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		const FRowSplit Split(EntityManager, Rows);
		if (!Split.ActiveRows.IsEmpty())
		{
			ExecuteAddRemoveColumns(EntityManager, Split.GetActiveView(), ElementsToAdd, ElementsToRemove);
		}
		if (!Split.DeferredRows.IsEmpty())
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
				Split.DeferredRows, MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FDirectContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);

		const FRowSplit Split(EntityManager, Rows);
		const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
		const EDataColumnOwnership Ownership =
			bHasDeferredRows ? EDataColumnOwnership::SourceShared : EDataColumnOwnership::MayConsume;

		if (!Split.ActiveRows.IsEmpty())
		{
			ExecuteAddRemoveColumnsWithData(EntityManager, Split.GetActiveView(), DataColumnsToAdd, {},
				bHasDeferredRows ? ElementsToRemove : MoveTemp(ElementsToRemove), Ownership);
		}
		if (bHasDeferredRows)
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddRemoveColumnsWithDataCommand(
				Split.GetDeferredView(), DataColumnsToAdd, {}, MoveTemp(ElementsToRemove));
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FDirectContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd,
		TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
		FMassEntityManager& EntityManager = Environment.Environment->GetMassEntityManager();
		FMassElementBitSet ZeroInitElements;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ZeroInitElements, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);

		const FRowSplit Split(EntityManager, Rows);
		const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
		const EDataColumnOwnership Ownership =
			bHasDeferredRows ? EDataColumnOwnership::SourceShared : EDataColumnOwnership::MayConsume;

		if (!Split.ActiveRows.IsEmpty())
		{
			ExecuteAddRemoveColumnsWithData(EntityManager, Split.GetActiveView(), DataColumnsToAdd,
				bHasDeferredRows ? ZeroInitElements : MoveTemp(ZeroInitElements),
				bHasDeferredRows ? ElementsToRemove : MoveTemp(ElementsToRemove), Ownership);
		}
		if (bHasDeferredRows)
		{
			Environment.Environment->GetDirectDeferredCommands().Queue_AddRemoveColumnsWithDataCommand(
				Split.GetDeferredView(), DataColumnsToAdd, MoveTemp(ZeroInitElements), MoveTemp(ElementsToRemove));
		}
	}

	//
	// FColumnManagementContextCapability: processor context, data column path
	//

	void FColumnManagementContextCapability::AddColumns(FProcessorContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumns)
	{
		AddColumns(Environment, Row, DataColumns, {});
	}

	void FColumnManagementContextCapability::AddColumns(FProcessorContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumns, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		TArrayView<FColumnCreationInfo> ScratchColumns =
			CopyDataColumnsToScratch(Environment.Environment.GetScratchBuffer(), DataColumns);
		FMassElementBitSet ZeroInit;
		ColumnsToBitSets(ZeroInit, ZeroInitializedColumns);
		FEnvironment* StorageEnvironment = &Environment.Environment;
		Environment.MassContext.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
			[StorageEnvironment, Row, ScratchColumns, ZeroInit = MoveTemp(ZeroInit)](FMassEntityManager& Manager) mutable
			{
				const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
				if (Manager.IsEntityActive(Entity))
				{
					ExecuteAddColumnsWithData(Manager, Row, ScratchColumns, MoveTemp(ZeroInit));
				}
				else if (Manager.IsEntityValid(Entity))
				{
					StorageEnvironment->GetDirectDeferredCommands().Queue_AddColumnsWithDataCommand(
						Row, ScratchColumns, MoveTemp(ZeroInit));
				}
			});
	}

	void FColumnManagementContextCapability::AddColumns(FProcessorContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumns)
	{
		AddColumns(Environment, Rows, DataColumns, {});
	}

	void FColumnManagementContextCapability::AddColumns(FProcessorContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumns, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		TArrayView<FColumnCreationInfo> ScratchColumns =
			CopyDataColumnsToScratch(Environment.Environment.GetScratchBuffer(), DataColumns);
		FRowHandleArray RowHandles(Rows);
		FMassElementBitSet ZeroInit;
		ColumnsToBitSets(ZeroInit, ZeroInitializedColumns);
		FEnvironment* StorageEnvironment = &Environment.Environment;
		Environment.MassContext.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
			[StorageEnvironment, RowHandles = MoveTemp(RowHandles), ScratchColumns, ZeroInit = MoveTemp(ZeroInit)]
			(FMassEntityManager& Manager) mutable
			{
				const FRowSplit Split(Manager, RowHandles.GetRows());
				const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
				if (!Split.ActiveRows.IsEmpty())
				{
					ExecuteAddColumnsWithData(Manager, Split.GetActiveView(), ScratchColumns,
						bHasDeferredRows ? ZeroInit : MoveTemp(ZeroInit),
						bHasDeferredRows ? EDataColumnOwnership::SourceShared : EDataColumnOwnership::MayConsume);
				}
				if (bHasDeferredRows)
				{
					StorageEnvironment->GetDirectDeferredCommands().Queue_AddColumnsWithDataCommand(
						Split.GetDeferredView(), ScratchColumns, MoveTemp(ZeroInit));
				}
			});
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FProcessorContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		AddRemoveColumns(Environment, Row, DataColumnsToAdd, {}, ColumnsToRemove);
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FProcessorContextEnvironment& Environment, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd,
		TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		TArrayView<FColumnCreationInfo> ScratchColumns =
			CopyDataColumnsToScratch(Environment.Environment.GetScratchBuffer(), DataColumnsToAdd);
		FMassElementBitSet ZeroInit;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ZeroInit, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		FEnvironment* StorageEnvironment = &Environment.Environment;
		Environment.MassContext.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
			[StorageEnvironment, Row, ScratchColumns, ZeroInit = MoveTemp(ZeroInit), ElementsToRemove = MoveTemp(ElementsToRemove)]
			(FMassEntityManager& Manager) mutable
			{
				const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
				if (Manager.IsEntityActive(Entity))
				{
					ExecuteAddRemoveColumnsWithData(Manager, Row, ScratchColumns, MoveTemp(ZeroInit), MoveTemp(ElementsToRemove));
				}
				else if (Manager.IsEntityValid(Entity))
				{
					Legacy::FCommandBuffer& CommandBuffer = StorageEnvironment->GetDirectDeferredCommands();
					CommandBuffer.Queue_AddColumnsWithDataCommand(Row, ScratchColumns, MoveTemp(ZeroInit));
					if (!ElementsToRemove.IsEmpty())
					{
						CommandBuffer.Queue_RemoveColumnsCommand(Row, MoveTemp(ElementsToRemove));
					}
				}
			});
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FProcessorContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		AddRemoveColumns(Environment, Rows, DataColumnsToAdd, {}, ColumnsToRemove);
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FProcessorContextEnvironment& Environment, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd,
		TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		TArrayView<FColumnCreationInfo> ScratchColumns =
			CopyDataColumnsToScratch(Environment.Environment.GetScratchBuffer(), DataColumnsToAdd);
		FRowHandleArray RowHandles(Rows);
		FMassElementBitSet ZeroInit;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ZeroInit, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		FEnvironment* StorageEnvironment = &Environment.Environment;
		Environment.MassContext.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
			[StorageEnvironment, RowHandles = MoveTemp(RowHandles), ScratchColumns,
				ZeroInit = MoveTemp(ZeroInit), ElementsToRemove = MoveTemp(ElementsToRemove)](FMassEntityManager& Manager) mutable
			{
				const FRowSplit Split(Manager, RowHandles.GetRows());
				const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
				if (!Split.ActiveRows.IsEmpty())
				{
					ExecuteAddRemoveColumnsWithData(Manager, Split.GetActiveView(), ScratchColumns,
						bHasDeferredRows ? ZeroInit : MoveTemp(ZeroInit),
						bHasDeferredRows ? ElementsToRemove : MoveTemp(ElementsToRemove),
						bHasDeferredRows ? EDataColumnOwnership::SourceShared : EDataColumnOwnership::MayConsume);
				}
				if (bHasDeferredRows)
				{
					StorageEnvironment->GetDirectDeferredCommands().Queue_AddRemoveColumnsWithDataCommand(
						Split.GetDeferredView(), ScratchColumns, MoveTemp(ZeroInit), MoveTemp(ElementsToRemove));
				}
			});
	}

	//
	// FColumnManagementContextCapability: processor context, zero-init path
	//

	void FColumnManagementContextCapability::AddColumns(FProcessorContextEnvironment& Environment, RowHandle Row,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, ZeroInitializedColumns);
		if (!Elements.IsEmpty())
		{
			FEnvironment* StorageEnvironment = &Environment.Environment;
			Environment.MassContext.Defer().PushCommand<FMassDeferredAddCommand>(
				[StorageEnvironment, Row, Elements = MoveTemp(Elements)](FMassEntityManager& Manager) mutable
				{
					const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
					if (Manager.IsEntityActive(Entity))
					{
						ExecuteAddColumns(Manager, Row, MoveTemp(Elements));
					}
					else if (Manager.IsEntityValid(Entity))
					{
						StorageEnvironment->GetDirectDeferredCommands().Queue_AddColumnsCommand(Row, MoveTemp(Elements));
					}
				});
		}
	}

	void FColumnManagementContextCapability::AddColumns(FProcessorContextEnvironment& Environment, FRowHandleArrayView Rows,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, ZeroInitializedColumns);
		if (!Elements.IsEmpty())
		{
			FRowHandleArray RowHandles(Rows);
			FEnvironment* StorageEnvironment = &Environment.Environment;
			Environment.MassContext.Defer().PushCommand<FMassDeferredAddCommand>(
				[StorageEnvironment, RowHandles = MoveTemp(RowHandles), Elements = MoveTemp(Elements)](FMassEntityManager& Manager) mutable
				{
					const FRowSplit Split(Manager, RowHandles.GetRows());
					const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
					if (!Split.ActiveRows.IsEmpty())
					{
						ExecuteAddColumns(Manager, Split.GetActiveView(), bHasDeferredRows ? Elements : MoveTemp(Elements));
					}
					if (bHasDeferredRows)
					{
						StorageEnvironment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
							Split.DeferredRows, MoveTemp(Elements), {});
					}
				});
		}
	}

	void FColumnManagementContextCapability::RemoveColumns(FProcessorContextEnvironment& Environment, RowHandle Row,
		TConstArrayView<const UScriptStruct*> Columns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, Columns);
		if (!Elements.IsEmpty())
		{
			FEnvironment* StorageEnvironment = &Environment.Environment;
			Environment.MassContext.Defer().PushCommand<FMassDeferredRemoveCommand>(
				[StorageEnvironment, Row, Elements = MoveTemp(Elements)](FMassEntityManager& Manager) mutable
				{
					const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
					if (Manager.IsEntityActive(Entity))
					{
						ExecuteRemoveColumns(Manager, Row, MoveTemp(Elements));
					}
					else if (Manager.IsEntityValid(Entity))
					{
						StorageEnvironment->GetDirectDeferredCommands().Queue_RemoveColumnsCommand(Row, MoveTemp(Elements));
					}
				});
		}
	}

	void FColumnManagementContextCapability::RemoveColumns(FProcessorContextEnvironment& Environment, FRowHandleArrayView Rows,
		TConstArrayView<const UScriptStruct*> Columns)
	{
		FMassElementBitSet Elements;
		ColumnsToBitSets(Elements, Columns);
		if (!Elements.IsEmpty())
		{
			FRowHandleArray RowHandles(Rows);
			FEnvironment* StorageEnvironment = &Environment.Environment;
			Environment.MassContext.Defer().PushCommand<FMassDeferredRemoveCommand>(
				[StorageEnvironment, RowHandles = MoveTemp(RowHandles), Elements = MoveTemp(Elements)](FMassEntityManager& Manager) mutable
				{
					const FRowSplit Split(Manager, RowHandles.GetRows());
					const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
					if (!Split.ActiveRows.IsEmpty())
					{
						ExecuteRemoveColumns(Manager, Split.GetActiveView(), bHasDeferredRows ? Elements : MoveTemp(Elements));
					}
					if (bHasDeferredRows)
					{
						StorageEnvironment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
							Split.DeferredRows, {}, MoveTemp(Elements));
					}
				});
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FProcessorContextEnvironment& Environment, RowHandle Row,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FMassElementBitSet ElementsToAdd;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ElementsToAdd, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		if (!ElementsToAdd.IsEmpty() || !ElementsToRemove.IsEmpty())
		{
			FEnvironment* StorageEnvironment = &Environment.Environment;
			Environment.MassContext.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
				[StorageEnvironment, Row, ElementsToAdd = MoveTemp(ElementsToAdd), ElementsToRemove = MoveTemp(ElementsToRemove)]
				(FMassEntityManager& Manager) mutable
				{
					const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row);
					if (Manager.IsEntityActive(Entity))
					{
						ExecuteAddRemoveColumns(Manager, Row, MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
					}
					else if (Manager.IsEntityValid(Entity))
					{
						StorageEnvironment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
							TConstArrayView<RowHandle>(&Row, 1), MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
					}
				});
		}
	}

	void FColumnManagementContextCapability::AddRemoveColumns(FProcessorContextEnvironment& Environment, FRowHandleArrayView Rows,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FMassElementBitSet ElementsToAdd;
		FMassElementBitSet ElementsToRemove;
		ColumnsToBitSets(ElementsToAdd, ZeroInitializedColumnsToAdd);
		ColumnsToBitSets(ElementsToRemove, ColumnsToRemove);
		if (!ElementsToAdd.IsEmpty() || !ElementsToRemove.IsEmpty())
		{
			FRowHandleArray RowHandles(Rows);
			FEnvironment* StorageEnvironment = &Environment.Environment;
			Environment.MassContext.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
				[StorageEnvironment, RowHandles = MoveTemp(RowHandles), ElementsToAdd = MoveTemp(ElementsToAdd),
					ElementsToRemove = MoveTemp(ElementsToRemove)](FMassEntityManager& Manager) mutable
				{
					const FRowSplit Split(Manager, RowHandles.GetRows());
					const bool bHasDeferredRows = !Split.DeferredRows.IsEmpty();
					if (!Split.ActiveRows.IsEmpty())
					{
						ExecuteAddRemoveColumns(Manager, Split.GetActiveView(),
							bHasDeferredRows ? ElementsToAdd : MoveTemp(ElementsToAdd),
							bHasDeferredRows ? ElementsToRemove : MoveTemp(ElementsToRemove));
					}
					if (bHasDeferredRows)
					{
						StorageEnvironment->GetDirectDeferredCommands().Queue_AddRemoveColumnsCommand(
							Split.DeferredRows, MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
					}
				});
		}
	}

	void FColumnManagementContextCapability::ApplyColumnOps(FMassEntityManager& EntityManager, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumns, FMassElementBitSet ElementsToAdd, FMassElementBitSet ElementsToRemove)
	{
		// The caller has already folded the data and zero-initialized column types into ElementsToAdd. The
		// cases below run from the widest operation to the narrowest so each row takes the cheapest entry
		// point that covers it, data columns first because those need a second pass over the fragments.
		const bool bHasData = !DataColumns.IsEmpty();
		const bool bHasAdds = !ElementsToAdd.IsEmpty();
		const bool bHasRemoves = !ElementsToRemove.IsEmpty();

		if (bHasData && bHasRemoves)
		{
			ExecuteAddRemoveColumnsWithData(EntityManager, Row, DataColumns, MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
		}
		else if (bHasData)
		{
			ExecuteAddColumnsWithData(EntityManager, Row, DataColumns, MoveTemp(ElementsToAdd));
		}
		else if (bHasAdds && bHasRemoves)
		{
			ExecuteAddRemoveColumns(EntityManager, Row, MoveTemp(ElementsToAdd), MoveTemp(ElementsToRemove));
		}
		else if (bHasAdds)
		{
			ExecuteAddColumns(EntityManager, Row, MoveTemp(ElementsToAdd));
		}
		else
		{
			ExecuteRemoveColumns(EntityManager, Row, MoveTemp(ElementsToRemove));
		}
	}

	FBuilderScope FColumnManagementContextCapability::CreateStagedBuilderScope(IContextEnvironment& Environment, RowHandle Row)
	{
		auto DispatchFn = [](void* ContextPtr, const RowHandle& TargetRow, FColumnOperationState& State)
		{
			IContextEnvironment* Env = static_cast<IContextEnvironment*>(ContextPtr);
			SecureDataColumnsToScratch(Env->GetEnvironment()->GetScratchBuffer(), State.DataColumns);
			Env->GetEnvironment()->GetStagedColumnRegistry().MergeRowOps(TargetRow, MoveTemp(State));
		};
		auto SecureFn = [](void* ContextPtr, FColumnOperationState& State)
		{
			IContextEnvironment* Env = static_cast<IContextEnvironment*>(ContextPtr);
			SecureDataColumnsToScratch(Env->GetEnvironment()->GetScratchBuffer(), State.DataColumns);
		};
		return FBuilderScope{&Environment, DispatchFn, Row, SecureFn};
	}

	FBatchBuilderScope FColumnManagementContextCapability::CreateStagedBuilderScope(IContextEnvironment& Environment, FRowHandleArrayView Rows)
	{
		auto DispatchFn = [](void* ContextPtr, const FRowHandleArrayView& TargetRows, FColumnOperationState& State)
		{
			IContextEnvironment* Env = static_cast<IContextEnvironment*>(ContextPtr);
			SecureDataColumnsToScratch(Env->GetEnvironment()->GetScratchBuffer(), State.DataColumns);
			// Every row shares one secured value, and FlushAll fans the entries out with ParallelFor, so the
			// order is undefined and no entry can be the last reader. InitializeFragmentData prefers
			// MoveConstructor whenever one is set, so clearing it here is what forces each entry to copy.
			for (FColumnCreationInfo& Info : State.DataColumns)
			{
				Info.MoveConstructor = nullptr;
			}
			FStagedColumnRegistry& Registry = Env->GetEnvironment()->GetStagedColumnRegistry();
			const int32 NumRows = TargetRows.Num();
			for (int32 Index = 0; Index < NumRows - 1; ++Index)
			{
				Registry.MergeRowOps(TargetRows[Index], State);
			}
			if (NumRows > 0)
			{
				Registry.MergeRowOps(TargetRows[NumRows - 1], MoveTemp(State));
			}
		};
		auto SecureFn = [](void* ContextPtr, FColumnOperationState& State)
		{
			IContextEnvironment* Env = static_cast<IContextEnvironment*>(ContextPtr);
			SecureDataColumnsToScratch(Env->GetEnvironment()->GetScratchBuffer(), State.DataColumns);
		};
		return FBatchBuilderScope{&Environment, DispatchFn, Rows, SecureFn};
	}

} // namespace UE::Editor::DataStorage::Queries
