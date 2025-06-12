// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Framework/TypedElementQueryContextImplementation.h"

class UEditorDataStorage;

namespace UE::Editor::DataStorage::Queries
{
	/** Query context implementation for single row queries that call into TEDS Direct API. */
	class FQueryContext_DirectSingleApi final : public SingleRowInfo
	{
	public:
		static const FName Name;

		explicit FQueryContext_DirectSingleApi(UEditorDataStorage& DataStorage);

		virtual bool CurrentRowHasColumns(TConstArrayView<const UScriptStruct*> ColumnTypes) const override;
		virtual RowHandle GetCurrentRow() const override;

		void SetCurrentRow(RowHandle Row);

	private:
		UEditorDataStorage& DataStorage;
		RowHandle CurrentRow = InvalidRowHandle;
	};
	
	using QueryContext_DirectSingleApi = TQueryContextImpl<FQueryContext_DirectSingleApi>;
} // namespace UE::Editor::DataStorage::Queries
