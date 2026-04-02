// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Queries/QueryContextCapabilities/SingleRow.h"

#include "Mass/EntityHandle.h"
#include "Queries/QueryContextCapabilities/EditorDataStorageContextEnvironment.h"
#include "Queries/TypedElementQueryContext_MassForwarder.h"
#include "TypedElementDatabaseEnvironment.h"

namespace UE::Editor::DataStorage::Queries
{
	bool FSingleRowInfoContextCapability::CurrentRowHasColumns(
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

	bool FSingleRowInfoContextCapability::CurrentRowHasColumns(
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
} // namespace UE::Editor::DataStorage::Queries
