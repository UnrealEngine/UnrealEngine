// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Framework/TypedElementQueryContextImplementation.h"
#include "Elements/Framework/TypedElementQueryFunctions.h"
#include "TypedElementDatabaseEnvironment.h"
#include "Queries/QueryContextCapabilities/EditorDataStorageDynamicColumnInfo.h"
#include "Queries/QueryContextCapabilities/RowBatch.h"
#include "Queries/QueryContextCapabilities/SingleRow.h"

struct FMassExecutionContext;

namespace UE::Editor::DataStorage::Queries
{
	struct FProcessorContextEnvironment final : IContextEnvironment
	{
		FProcessorContextEnvironment(FEnvironment& Environment, FMassExecutionContext& MassContext);

		virtual FEnvironment* GetEnvironment() override;
		virtual const FEnvironment* GetEnvironment() const override;
		
		virtual FRowHandleArrayView GetBatchRows() const override;
		virtual void GetConstColumns(TArrayView<const void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) const override;
		virtual void GetMutableColumns(TArrayView<void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) override;
		virtual void SetCurrentRow(RowHandle Row) override;
		
		FEnvironment& Environment;
		FMassExecutionContext& MassContext;
		RowHandle CurrentRow = InvalidRowHandle;
	};

	using QueryContext_ProcessorApi = TQueryContextImpl<FProcessorContextEnvironment,
		FSingleRowInfoContextCapability,
		FRowBatchInfoContextCapability,
		FDynamicColumnInfoContextCapability>;
} // namespace UE::Editor::DataStorage::Queries
