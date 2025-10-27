// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsOperationsFactory.h"

#include "Algo/AnyOf.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsOperationsColumns.h"
#include "TedsQueryNode.h"
#include "TedsQueryStackExecutor.h"
#include "TedsRowQueryResultsNode.h"

bool UOperationsFactory::FDefaultLess::operator()(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle A,
	UE::Editor::DataStorage::RowHandle B) const
{
	using namespace UE::Editor::DataStorage;
	// First sort by priority column.
	{
		const Operations::FPriorityColumn* ColumnA = Storage.GetColumn<Operations::FPriorityColumn>(A);
		const Operations::FPriorityColumn* ColumnB = Storage.GetColumn<Operations::FPriorityColumn>(B);
		int64 PriorityA = ColumnA ? ColumnA->Value : 0;
		int64 PriorityB = ColumnB ? ColumnB->Value : 0;
		if (PriorityA != PriorityB)
		{
			return PriorityA > PriorityB; // Highest priority should be the first element.
		}
	}
	// Second sort by name column.
	{
		const Operations::FNameColumn* ColumnA = Storage.GetColumn<Operations::FNameColumn>(A);
		const Operations::FNameColumn* ColumnB = Storage.GetColumn<Operations::FNameColumn>(B);
		FName NameA = ColumnA ? ColumnA->Value : FName();
		FName NameB = ColumnB ? ColumnB->Value : FName();
		if (int32 Result = NameA.Compare(NameB); Result != 0)
		{
			return Result < 0;
		}
	}
	// Third sort by row handle.
	return A < B;
}

UOperationsFactory::UOperationsFactory()
	: StoragePtr(nullptr)
	, OperationTable(UE::Editor::DataStorage::InvalidTableHandle)
	, QueryNode()
	, ResultsNode()
	, Executor()
{
}

UOperationsFactory::~UOperationsFactory()
{
}

void UOperationsFactory::PreRegister(UE::Editor::DataStorage::ICoreProvider& Storage)
{
	StoragePtr = &Storage;
}

void UOperationsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage)
{
	static const FName OperationTableName("OperationsTable");
	OperationTable = Storage.RegisterTable<FOperationApplyColumn>(OperationTableName);
}

void UOperationsFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& Storage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::QueryStack;

	FQueryDescription QueryDescription;
	GetQueryDescription(QueryDescription);

	QueryNode   = MakeShared<FQueryNode>(Storage, MoveTemp(QueryDescription));
	ResultsNode = MakeShared<FRowQueryResultsNode>(Storage, QueryNode, FRowQueryResultsNode::ESyncFlags::RefreshOnUpdate);
	Executor    = MakeShared<FExplicitUpdateExecutor>("Operations", ResultsNode);
}

UE::Editor::DataStorage::RowHandle UOperationsFactory::AddOperation(FName Name,
	TNotNull<UE::Editor::DataStorage::Operations::FApplyCallback> Operation,
	UE::Editor::DataStorage::Operations::FTestCallback Test,
	UE::Editor::DataStorage::Operations::FProbeCallback Probe, int64 Priority)
{
	using namespace UE::Editor::DataStorage;

	if (OperationTable == InvalidTableHandle)
	{
		return InvalidRowHandle;
	}

	RowHandle Row = StoragePtr->AddRow(OperationTable);
	if (Row != InvalidRowHandle)
	{
		StoragePtr->AddColumn(Row, Operations::FApplyColumn{ .Callback = MoveTemp(Operation) });
		if (Name != NAME_None)
		{
			StoragePtr->AddColumn(Row, Operations::FNameColumn{ .Value = MoveTemp(Name) });
		}
		if (Test)
		{
			StoragePtr->AddColumn(Row, Operations::FTestColumn{ .Callback = MoveTemp(Test) });
		}
		if (Probe)
		{
			StoragePtr->AddColumn(Row, Operations::FProbeColumn{ .Callback = MoveTemp(Probe) });
		}
		if (Priority != DefaultPriority)
		{
			StoragePtr->AddColumn(Row, Operations::FPriorityColumn{ .Value = Priority });
		}
	}
	return Row;	
}

void UOperationsFactory::GetOperations(TArray<UE::Editor::DataStorage::RowHandle>& OutRows, UE::Editor::DataStorage::RowHandle InputRow,
	const FFilter& Filter, const FLess& Less) const
{
	using namespace UE::Editor::DataStorage;
	
	OutRows.Empty();
	if (!Executor)
	{
		return;
	}
	
	Executor->Update();
	FRowHandleArrayView AllRows = ResultsNode->GetRows();
	if (AllRows.IsEmpty())
	{
		return;
	}

	for (RowHandle Row : AllRows)
	{
		if (Row == InvalidRowHandle)
		{
			continue;
		}

		if (Filter && !Filter(*StoragePtr, Row))
		{
			continue;
		}

		const Operations::FProbeColumn* ProbeColumn = StoragePtr->GetColumn<Operations::FProbeColumn>(Row);
		if (ProbeColumn && ProbeColumn->Callback && !ProbeColumn->Callback(*StoragePtr, InputRow))
		{
			continue;
		}

		OutRows.Add(Row);
	}

	if (Less)
	{
		Algo::Sort(OutRows, [this, &Less](RowHandle A, RowHandle B) { return Less(*StoragePtr, A, B); });
	}
}

UE::Editor::DataStorage::RowHandle UOperationsFactory::Test(UE::Editor::DataStorage::RowHandle InputRow, const FFilter& Filter, const FLess& Less) const
{
	using namespace UE::Editor::DataStorage;
	
	TArray<RowHandle> OperationRows;
	GetOperations(OperationRows, InputRow, Filter, Less);
	for (RowHandle OperationRow : OperationRows)
	{
		const Operations::FTestColumn* TestColumn = StoragePtr->GetColumn<Operations::FTestColumn>(OperationRow);
		// No column equals validity.
		if (!TestColumn || !TestColumn->Callback || TestColumn->Callback(*StoragePtr, InputRow))
		{
			return OperationRow;
		}
	}
	return InvalidRowHandle;
}

TOptional<UE::Editor::DataStorage::Operations::FResult> UOperationsFactory::Apply(UE::Editor::DataStorage::RowHandle InputRow, const FFilter& Filter,
	const FLess& Less) const
{
	using namespace UE::Editor::DataStorage;
	
	TArray<RowHandle> OperationRows;
	GetOperations(OperationRows, InputRow, Filter, Less);
	for (RowHandle OperationRow : OperationRows)
	{
		const Operations::FApplyColumn* ApplyColumn = StoragePtr->GetColumn<Operations::FApplyColumn>(OperationRow);
		if (ApplyColumn && ApplyColumn->Callback)
		{
			if (TOptional<Operations::FResult> Result = ApplyColumn->Callback(*StoragePtr, InputRow))
			{
				return Result; // Return the first successful result.
			}
		}
	}
	return {};
}

void UOperationsFactory::GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	OutDescription = Select().Where().All<Operations::FApplyColumn>().Compile();
}
