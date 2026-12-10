// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ProcessingTypes.h"
#include "Mass/ArchetypeTypes.h"
#include <atomic>

#define UE_API MASSCORE_API

class UObject;
struct FMassEntityManager;
struct FMassEntityHandle;

namespace UE::Mass::Utils
{

/**
 * Function pointer bridging to world-aware code: given an owner object, determines the processor execution
 * flags from the owner's world. Bound by the MassEntity module's startup (see MassWorldUtils.cpp)
 * and cleared at its shutdown; call through DetermineProcessorExecutionFlagsForOwner below rather than
 * directly. Published atomically (release-store on bind, acquire-load on read), following the same
 * publication discipline as UE::Mass::Logging's hooks, since a module teardown (hot reload, plugin/module
 * unload) can overlap in-flight readers.
 */
using FDetermineOwnerExecutionFlagsFn = EProcessorExecutionFlags (*)(const UObject* Owner, EProcessorExecutionFlags ExecutionFlagsOverride);
UE_API extern std::atomic<FDetermineOwnerExecutionFlagsFn> DetermineOwnerExecutionFlagsHook;

#if WITH_MASSENTITY_DEBUG
/**
 * Debug-only bridge to world-aware code: produces a human-readable net-mode description for the world the
 * given owner belongs to. Bound by the MassEntity module's startup (see MassWorldUtils.cpp) with the
 * same atomic publication as the other hooks; unbound (e.g. no world-aware binding present) yields empty.
 */
using FDebugGetOwnerNetModeDescriptionFn = FString (*)(const UObject* Owner);
UE_API extern std::atomic<FDebugGetOwnerNetModeDescriptionFn> DebugGetOwnerNetModeDescriptionHook;

/** Calls through DebugGetOwnerNetModeDescriptionHook; returns an empty string when the hook is unbound. */
UE_API FString DebugGetOwnerNetModeDescription(const UObject* Owner);
#endif // WITH_MASSENTITY_DEBUG

/**
 * Determines the execution flags to use for processors owned (directly or indirectly) by Owner, based on the
 * world Owner belongs to (if any) and 'ExecutionFlagsOverride'. World interpretation is delegated to
 * DetermineOwnerExecutionFlagsHook; with the hook unbound (which is unexpected while the MassEntity module
 * is loaded, and gets flagged with an ensure) the function falls back to the override, or
 * EProcessorExecutionFlags::All when no override is given.
 * Named distinctly from the UWorld-flavored DetermineProcessorExecutionFlags (MassWorldUtils.h) so
 * calls never silently switch overloads based on which headers a translation unit happens to include.
 */
UE_API extern EProcessorExecutionFlags DetermineProcessorExecutionFlagsForOwner(const UObject* Owner, EProcessorExecutionFlags ExecutionFlagsOverride = EProcessorExecutionFlags::None);

/**
 * Fills OutEntityCollections with per-archetype FMassArchetypeEntityCollection instances.
 * @param DuplicatesHandling used to inform the function whether to expect duplicates.
 */
UE_API extern void CreateEntityCollections(const FMassEntityManager& EntityManager, const TConstArrayView<FMassEntityHandle> Entities
	, const FMassArchetypeEntityCollection::EDuplicatesHandling DuplicatesHandling, TArray<FMassArchetypeEntityCollection>& OutEntityCollections);

/**
* AbstractSort is a sorting function that only needs to know how many items there are, how to compare items
* at individual locations - where location is in [0, NumElements) - and how to swap two elements at given locations.
* The main use case is to sort multiple arrays while keeping them in sync. For example:
*
* TArray<float> Lead = { 3.1, 0.2, 2.6, 1.0 };
* TArray<UObject*> Payload = { A, B, C, D };
*
* AbstractSort(Lead.Num()											// NumElements
* 	, [&Lead](const int32 LHS, const int32 RHS)					// Predicate
*		{
*			return Lead[LHS] < Lead[RHS];
*		}
* 	, [&Lead, &Payload](const int32 A, const int32 B)			// SwapFunctor
*	 	{
*			Swap(Lead[A], Lead[B]);
* 			Swap(Payload[A], Payload[B]);
*		}
* );
*/
template<typename TPred, typename TSwap>
inline void AbstractSort(const int32 NumElements, TPred&& Predicate, TSwap&& SwapFunctor)
{
	if (NumElements == 0)
	{
		return;
	}

	TArray<int32> Indices;
	Indices.AddUninitialized(NumElements);
	int i = 0;
	do
	{
		Indices[i] = i;
	} while (++i < NumElements);

	Indices.Sort(Predicate);

	for (i = 0; i < NumElements; ++i)
	{
		int32 SwapFromIndex = Indices[i];
		while (SwapFromIndex < i)
		{
			SwapFromIndex = Indices[SwapFromIndex];
		}

		if (SwapFromIndex != i)
		{
			SwapFunctor(i, SwapFromIndex);
		}
	}
}

} // namespace UE::Mass::Utils
#undef UE_API
