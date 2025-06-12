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
} // namespace UE::Editor::DataStorage::Queries