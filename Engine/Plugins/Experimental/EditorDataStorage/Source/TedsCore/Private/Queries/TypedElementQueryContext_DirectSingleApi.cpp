// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/TypedElementQueryContext_DirectSingleApi.h"
#include "TypedElementDatabase.h"

namespace UE::Editor::DataStorage::Queries
{
	const FName FQueryContext_DirectSingleApi::Name = "FQueryContext_DirectSingleApi";

	FQueryContext_DirectSingleApi::FQueryContext_DirectSingleApi(UEditorDataStorage& DataStorage)
		: DataStorage(DataStorage)
	{
	}

	bool FQueryContext_DirectSingleApi::CurrentRowHasColumns(TConstArrayView<const UScriptStruct*> ColumnTypes) const
	{
		return DataStorage.HasColumns(CurrentRow, ColumnTypes);
	}

	RowHandle FQueryContext_DirectSingleApi::GetCurrentRow() const
	{
		return CurrentRow;
	}

	void FQueryContext_DirectSingleApi::SetCurrentRow(RowHandle Row)
	{
		CurrentRow = Row;
	}

	void FQueryContext_DirectSingleApi::GetConstColumns(TArrayView<const void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes)
	{
		const void** ColumnsDataIt = ColumnsData.GetData();
		const UEditorDataStorage& ConstDataStorage = DataStorage;
		for (const UScriptStruct* ColumnType : ColumnTypes)
		{
			*ColumnsDataIt++ = DataStorage.GetColumnData(CurrentRow, ColumnType);
		}
	}

	void FQueryContext_DirectSingleApi::GetMutableColumns(TArrayView<void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes)
	{
		void** ColumnsDataIt = ColumnsData.GetData();
		for (const UScriptStruct* ColumnType : ColumnTypes)
		{
			*ColumnsDataIt++ = DataStorage.GetColumnData(CurrentRow, ColumnType);
		}
	}

} // namespace UE::Editor::DataStorage::Queries