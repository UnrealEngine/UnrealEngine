// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsDropOperationsFactory.h"

#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "TedsDropOperationsColumns.h"
#include "TedsOperationsColumns.h"
#include "TedsQueryNode.h"

UDropOperationsFactory::UDropOperationsFactory()
	: UOperationsFactory()
	, InputTable(UE::Editor::DataStorage::InvalidTableHandle)
	, InputTableNoDescription(UE::Editor::DataStorage::InvalidTableHandle)
{
}

UDropOperationsFactory::~UDropOperationsFactory()
{
}

void UDropOperationsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage)
{
	static const FName OperationTableName                   = FName("DragAndDropOperationsTable");
	static const FName InputTableName              = FName("DragAndDropOperationsInputTable");
	static const FName InputTableNameNoDescription = FName("DragAndDropOperationsInputTableNoDescription");

	using namespace UE::Editor::DataStorage;

	OperationTable = Storage.RegisterTable<Operations::FApplyColumn, DragAndDrop::FOperationTag>(OperationTableName);
	InputTable = Storage.RegisterTable<DragAndDrop::FTargetColumn, DragAndDrop::FSourceColumn, DragAndDrop::FDescriptionColumn>(InputTableName);
	InputTableNoDescription = Storage.RegisterTable<DragAndDrop::FTargetColumn, DragAndDrop::FSourceColumn>(InputTableNameNoDescription);
}

UE::Editor::DataStorage::RowHandle UDropOperationsFactory::CreateInputRow(UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle SourceRow, bool bAddDescription)
{
	using namespace UE::Editor::DataStorage;

	TableHandle Table = bAddDescription ? InputTable : InputTableNoDescription;
	if (Table == InvalidTableHandle)
	{
		return InvalidRowHandle;
	}

	RowHandle InputRow = StoragePtr->AddRow(Table);
	StoragePtr->AddColumn(InputRow, DragAndDrop::FTargetColumn{ .Value = TargetRow });
	StoragePtr->AddColumn(InputRow, DragAndDrop::FSourceColumn{ .Value = SourceRow });
	return InputRow;
}

UE::Editor::DataStorage::FScopedRow UDropOperationsFactory::CreateInputRowScoped(UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle SourceRow, bool bAddDescription)
{
	return { StoragePtr, CreateInputRow(TargetRow, SourceRow, bAddDescription) };
}

void UDropOperationsFactory::GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	OutDescription = Select().Where().All<Operations::FApplyColumn, DragAndDrop::FOperationTag>().Compile();
}
