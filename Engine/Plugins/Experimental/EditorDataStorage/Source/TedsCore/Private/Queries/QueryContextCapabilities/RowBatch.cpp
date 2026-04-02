// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Queries/QueryContextCapabilities/RowBatch.h"

#include "Mass/EntityHandle.h"
#include "Queries/TypedElementQueryContext_DirectSingleApi.h"
#include "Queries/TypedElementQueryContext_MassForwarder.h"
#include "TypedElementDatabase.h"
#include "TypedElementDatabaseEnvironment.h"
#include "TypedElementUtils.h"

namespace UE::Editor::DataStorage::Queries
{
	//
	// IContextEnvironment
	//

	uint32 FRowBatchInfoContextCapability::GetBatchRowCount(const IContextEnvironment& Environment)
	{
		return Environment.GetBatchRows().Num();
	}

	FRowHandleArrayView FRowBatchInfoContextCapability::GetBatchRowHandles(const IContextEnvironment& Environment)
	{
		return Environment.GetBatchRows();
	}

	bool FRowBatchInfoContextCapability::CurrentBatchTableHasColumns(
		const IContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns)
	{
		// Pick the first row since all rows in a batch are in the same table.
		if (FRowHandleArrayView Rows = Environment.GetBatchRows(); !Rows.IsEmpty())
		{
			FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Rows[0]);
			FMassArchetypeHandle Archetype = Environment.GetEnvironment()->GetMassEntityManager().GetArchetypeForEntity(Entity);
			const FMassElementBitSet& ArchetypeBits = Archetype.GetCompositionBitSetChecked();
			for (const UScriptStruct* Column : Columns)
			{
				if (!ArchetypeBits.Contains(Column))
				{
					return false;
				}
			}
			return true;
		}
		return false;
	}




	//
	// FProcessorContextEnvironment
	// 

	bool FRowBatchInfoContextCapability::CurrentBatchTableHasColumns(
		const FProcessorContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns)
	{
		const FMassExecutionContext& Context = Environment.MassContext;
		for (const UScriptStruct* Column : Columns)
		{
			if (!Context.DoesArchetypeHaveElement(Column))
			{
				return false;
			}
		}
		return true;
	}

	const void* FRowBatchInfoContextCapability::GetColumnBatchAddress(
		const FProcessorContextEnvironment& Environment, const UScriptStruct* ColumnType)
	{
		checkf(UE::Mass::IsA<FMassFragment>(ColumnType), TEXT("Trying to retrieve a data pointer for column '%s' which doesn't have data."),
			ColumnType ? *ColumnType->GetName() : TEXT("<null>"));
		return Environment.MassContext.GetFragmentView(ColumnType).GetData();
	}

	void* FRowBatchInfoContextCapability::GetMutableColumnBatchAddress(
		FProcessorContextEnvironment& Environment, const UScriptStruct* ColumnType)
	{
		checkf(UE::Mass::IsA<FMassFragment>(ColumnType), TEXT("Trying to retrieve a data pointer for column '%s' which doesn't have data."),
			ColumnType ? *ColumnType->GetName() : TEXT("<null>"));
		return Environment.MassContext.GetMutableFragmentView(ColumnType).GetData();
	}

	
	
	//
	// FDirectContextEnvironment
	//

	const void* FRowBatchInfoContextCapability::GetColumnBatchAddress(const FDirectContextEnvironment& Environment, const UScriptStruct* ColumnType)
	{
		checkf(UE::Mass::IsA<FMassFragment>(ColumnType), TEXT("Trying to retrieve a data pointer for column '%s' which doesn't have data."),
			ColumnType ? *ColumnType->GetName() : TEXT("<null>"));
		
		return !Environment.Rows.IsEmpty()
			? Environment.DirectContext->GetColumnData(*Environment.Rows.GetData(), ColumnType)
			: nullptr;
	}

	void* FRowBatchInfoContextCapability::GetMutableColumnBatchAddress(FDirectContextEnvironment& Environment, const UScriptStruct* ColumnType)
	{
		checkf(UE::Mass::IsA<FMassFragment>(ColumnType), TEXT("Trying to retrieve a data pointer for column '%s' which doesn't have data."),
			ColumnType ? *ColumnType->GetName() : TEXT("<null>"));
		return !Environment.Rows.IsEmpty()
			? Environment.DirectContext->GetColumnData(*Environment.Rows.GetData(), ColumnType)
			: nullptr;
	}
} // namespace UE::Editor::DataStorage::Queries
