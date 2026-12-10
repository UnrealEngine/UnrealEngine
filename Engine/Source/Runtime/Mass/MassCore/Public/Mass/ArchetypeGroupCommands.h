// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ArchetypeGroup.h"
#include "Mass/Commands.h"

#if CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG
#	define DEBUG_NAME(Name) , FName(TEXT(Name))
#	define DEBUG_NAME_PARAM(Name) , const FName InDebugName = TEXT(Name)
#	define FORWARD_DEBUG_NAME_PARAM , InDebugName
#else
#	define DEBUG_NAME(Name)
#	define DEBUG_NAME_PARAM(Name)
#	define FORWARD_DEBUG_NAME_PARAM
#endif // CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG

namespace UE::Mass::Command
{
	//-----------------------------------------------------------------------------
	// FGroupEntities
	//-----------------------------------------------------------------------------
	/**
	 * Batches archetype group assignments for a deferred flush.
	 * Run() applies pending groups in ascending group ID order, so an entity filed under several IDs of one
	 * type keeps the highest - mirrors the deepest-wins arbitration FRelationManager::CreateRelationInstances
	 * gets by iterating depths upward.
	 * Pending groups stay invisible to FMassEntityManager::GetGroupForEntity until the flush.
	 * A hierarchy chain built by successive deferred calls within one processing window comes out flattened;
	 * see FRelationManager::CreateRelationInstances.
	 */
	struct FGroupEntities : public FMassBatchedEntityCommand
	{
		using Super = FMassBatchedEntityCommand;
		FGroupEntities()
			: Super(EMassCommandOperationType::ChangeComposition DEBUG_NAME("GroupEntities"))
		{}

		void Add(FArchetypeGroupHandle GroupHandle, TArray<FMassEntityHandle>&& Entities)
		{
			Groups.FindOrAdd(GroupHandle).Append(MoveTemp(Entities));
			bHasWork = true;
		}

	protected:
		virtual void Reset() override
		{
			Groups.Reset();
			Super::Reset();
		}

		virtual SIZE_T GetAllocatedSize() const override
		{
			SIZE_T AllocatedSize = Super::GetAllocatedSize() + Groups.GetAllocatedSize();
			for (const TPair<FArchetypeGroupHandle, TArray<FMassEntityHandle>>& Group : Groups)
			{
				AllocatedSize += Group.Value.GetAllocatedSize();
			}
			return AllocatedSize;
		}

#if CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG
		virtual int32 GetNumOperationsStat() const override
		{
			int32 NumOperations = 0;
			for (const TPair<FArchetypeGroupHandle, TArray<FMassEntityHandle>>& Group : Groups)
			{
				NumOperations += Group.Value.Num();
			}
			return NumOperations;
		}
#endif // CSV_PROFILER_STATS || WITH_MASSENTITY_DEBUG

		virtual void Run(FMassEntityManager& EntityManager) override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MassCommandGroupEntities_Execute);

			// grouping is last-write-wins per group type, so arbitration between IDs of one type must come from application order,
			// not TMap iteration order: FArchetypeGroupHandle::operator< orders by type then by ID, which KeySort below relies on
			Groups.KeySort(TLess<FArchetypeGroupHandle>());

			for (const TPair<FArchetypeGroupHandle, TArray<FMassEntityHandle>>& Group : Groups)
			{
				TArray<FMassArchetypeEntityCollection> CollectionsAtLevel;
				UE::Mass::Utils::CreateEntityCollections(EntityManager, Group.Value
					, FMassArchetypeEntityCollection::EDuplicatesHandling::FoldDuplicates
					, CollectionsAtLevel);

				EntityManager.BatchGroupEntities(Group.Key, CollectionsAtLevel);
			}
		}

		TMap<FArchetypeGroupHandle, TArray<FMassEntityHandle>> Groups;
	};

} // namespace UE::Mass::Command
