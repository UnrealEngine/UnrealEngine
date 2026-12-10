// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/QueryContextCapabilities/RowManagement.h"

#include "Mass/Commands.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Queries/DirectContextEnvironment.h"
#include "Queries/ProcessorContextEnvironment.h"
#include "TypedElementDatabase.h"
#include "TypedElementDatabaseEnvironment.h"
#include "TypedElementDatabaseIndexTable.h"

namespace UE::Editor::DataStorage::Queries
{
	RowHandle FRowManagementContextCapability::ReserveRow(IContextEnvironment& Environment)
	{
		return FTedsRowHandle{ Environment.GetEnvironment()->GetMassEntityManager().ReserveEntity().AsNumber() };
	}

	void FRowManagementContextCapability::RemoveRow(FDirectContextEnvironment& Environment, RowHandle Row)
	{
		// Rows can be removed from destructors that run after the data storage has been reset.
		if (FEnvironment* TedsEnvironment = Environment.GetEnvironment())
		{
			FMassEntityManager& EntityManager = TedsEnvironment->GetMassEntityManager();
			const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row.AsNumber());
			if (EntityManager.IsEntityValid(Entity))
			{
				if (EntityManager.IsEntityBuilt(Entity))
				{
					UEditorDataStorage::FActiveCallScope ActiveScope(*Environment.DirectContext);
					EntityManager.DestroyEntity(Entity);
				}
				else
				{
					EntityManager.ReleaseReservedEntity(Entity);
				}
				TedsEnvironment->GetMappingTable().MarkDirty();
			}
		}
	}

	void FRowManagementContextCapability::RemoveRow(FProcessorContextEnvironment& Environment, RowHandle Row)
	{
		Environment.MassContext.Defer().DestroyEntity(FMassEntityHandle::FromNumber(Row.AsNumber()));
		Environment.Environment.GetMappingTable().MarkDirty();
	}
} // namespace UE::Editor::DataStorage::Queries
