// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsDropOperationsFactory.h"

#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "TedsDropOperationsColumns.h"
#include "TedsOperationsColumns.h"
#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"

UDropOperationsFactory::UDropOperationsFactory()
	: UOperationsFactory()
	, InputTable()
{
}

UDropOperationsFactory::~UDropOperationsFactory()
{
}

void UDropOperationsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage)
{
	static const FName TableName      = FName("DragAndDropOperationsTable");
	static const FName InputTableName = FName("DragAndDropOperationsInputTable");
	
	using namespace UE::Editor::DataStorage;
	
	Table      = Storage.RegisterTable<Operations::FApplyColumn, DragAndDrop::FOperationTag>(TableName);
	InputTable = Storage.RegisterTable<DragAndDrop::FTargetColumn, DragAndDrop::FSourceColumn>(InputTableName);
}

UE::Editor::DataStorage::FScopedRow UDropOperationsFactory::CreateInputRow(UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle SourceRow, bool bAddDescription)
{	
	using namespace UE::Editor::DataStorage;

	if (!StoragePtr->IsRowAvailable(TargetRow) || !StoragePtr->IsRowAvailable(SourceRow))
	{
		return { StoragePtr, InvalidRowHandle };
	}

	if (InputTable == InvalidTableHandle)
	{
		return { StoragePtr, InvalidRowHandle };
	}

	RowHandle InputRow = StoragePtr->AddRow(InputTable);
	StoragePtr->AddColumn(InputRow, DragAndDrop::FTargetColumn{ .Value = TargetRow });
	StoragePtr->AddColumn(InputRow, DragAndDrop::FSourceColumn{ .Value = SourceRow });
	if (bAddDescription)
	{
		StoragePtr->AddColumn<DragAndDrop::FDescriptionColumn>(InputRow);
	}
	return { StoragePtr, InputRow };
}

void UDropOperationsFactory::GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	OutDescription = Select().Where().All<Operations::FApplyColumn, DragAndDrop::FOperationTag>().Compile();
}
