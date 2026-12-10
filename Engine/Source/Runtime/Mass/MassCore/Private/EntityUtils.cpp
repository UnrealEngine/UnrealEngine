// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityUtils.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityManager.h"
#include "Modules/ModuleManager.h"

namespace UE::Mass::Utils
{

std::atomic<FDetermineOwnerExecutionFlagsFn> DetermineOwnerExecutionFlagsHook = nullptr;

#if WITH_MASSENTITY_DEBUG
std::atomic<FDebugGetOwnerNetModeDescriptionFn> DebugGetOwnerNetModeDescriptionHook = nullptr;
FString DebugGetOwnerNetModeDescription(const UObject* Owner)
{
	if (const FDebugGetOwnerNetModeDescriptionFn DescriptionHook = DebugGetOwnerNetModeDescriptionHook.load(std::memory_order_acquire))
	{
		return (*DescriptionHook)(Owner);
	}
	return FString();
}
#endif // WITH_MASSENTITY_DEBUG

EProcessorExecutionFlags DetermineProcessorExecutionFlagsForOwner(const UObject* Owner, const EProcessorExecutionFlags ExecutionFlagsOverride)
{
	if (const FDetermineOwnerExecutionFlagsFn DetermineHook = DetermineOwnerExecutionFlagsHook.load(std::memory_order_acquire))
	{
		return (*DetermineHook)(Owner, ExecutionFlagsOverride);
	}
	// The fallback answers All (matching the old no-world, non-editor behavior), which is the most
	// permissive value - a pipeline built against it gets too many processors, not too few. That's not
	// a state to reach silently when the module binding the hook is expected around. Standalone
	// MassCore-only binaries have no MassEntity module and legitimately run on the fallback; ModuleExists
	// supplies that presence bit (discoverability, not startup completion - same trade as the load-order
	// guard in FMassEntityManager::Initialize).
	static const bool bMassEntityModulePresent = FModuleManager::Get().ModuleExists(TEXT("MassEntity"));
	ensureMsgf(!bMassEntityModulePresent, TEXT("%hs called with DetermineOwnerExecutionFlagsHook unbound (before MassEntity module startup"
		" or after its shutdown); falling back to the override or EProcessorExecutionFlags::All"), __FUNCTION__);
	return ExecutionFlagsOverride != EProcessorExecutionFlags::None
		? ExecutionFlagsOverride
		: EProcessorExecutionFlags::All;
}

void CreateEntityCollections(const FMassEntityManager& EntityManager, const TConstArrayView<FMassEntityHandle> Entities
	, const FMassArchetypeEntityCollection::EDuplicatesHandling DuplicatesHandling, TArray<FMassArchetypeEntityCollection>& OutEntityCollections)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("Mass_CreateEntityCollections");

	// find first valid entity
	int32 EntityIndex = 0;
	for (; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		if (EntityManager.IsEntityValid(Entities[EntityIndex]))
		{
			break;
		}
	}

	if (EntityIndex >= Entities.Num())
	{
		// no valid entities
		return;
	}

	FMassArchetypeHandle Archetype = EntityManager.GetArchetypeForEntityUnsafe(Entities[EntityIndex]);
	if (Entities.Num() - EntityIndex == 1)
	{
		// common, trivial case, so we can handle it directly
		OutEntityCollections.Add(FMassArchetypeEntityCollection(Archetype, Entities[EntityIndex]));
		return;
	}

	TMap<const FMassArchetypeHandle, TArray<FMassEntityHandle>> ArchetypeToEntities;

	TArray<FMassEntityHandle>* PerArchetypeEntities = &ArchetypeToEntities.Add(Archetype);
	PerArchetypeEntities->Add(Entities[EntityIndex++]);

	for (; EntityIndex < Entities.Num(); ++EntityIndex)
	{
		const FMassEntityHandle& Entity = Entities[EntityIndex];
		if (EntityManager.IsEntityValid(Entity))
		{
			FMassArchetypeHandle LocalArchetype = EntityManager.GetArchetypeForEntityUnsafe(Entity);
			if (Archetype != LocalArchetype)
			{
				Archetype = LocalArchetype;
				PerArchetypeEntities = &ArchetypeToEntities.FindOrAdd(Archetype);
			}

			PerArchetypeEntities->Add(Entity);
		}
	}

	for (auto& Pair : ArchetypeToEntities)
	{
		OutEntityCollections.Add(FMassArchetypeEntityCollection(Pair.Key, Pair.Value, DuplicatesHandling));
	}
}

} // namespace UE::Mass::Utils
