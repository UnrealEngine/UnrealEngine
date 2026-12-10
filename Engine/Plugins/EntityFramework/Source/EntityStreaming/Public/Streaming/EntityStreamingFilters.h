// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include <atomic>

class UClass;
class UWorld;

/**
 * Streaming filters.
 *
 * An entity lists filters in its streaming_component: that list is a group, which allows what any of its filters
 * allows (the least restrictive state of its filters). An entity is also filtered by the groups of the entities above
 * it, and every group must allow it. A streaming cell carries the groups of its entities
 * (FEntityStreamingCell::Filters): whatever the distance, it takes the most restrictive state of its groups.
 * Entity streaming does not know what a filter means: a client (data layers, for one) owns a filter and sets its state.
 *
 * A filter is identified by its class, a class deriving from verse::streaming_filter that an entity lists in its
 * streaming_component. Entity streaming never creates an instance of it.
 */
enum class EEntityStreamingFilterState : uint8
{
	/** The filter does not allow the cell: a cell is not loaded, and is unloaded if it was. The state of a filter nobody set. */
	Excluded,
	/** The cell may be loaded, but is not initialized. */
	LoadOnly,
	/** The filter does not restrict the cell. */
	Included
};

namespace UE::EntityStreaming
{
	/** Sets the state of a filter in a world. Game thread. Cells follow at the next streaming update. */
	ENTITYSTREAMING_API void SetFilterState(const UWorld* InWorld, const UClass* InFilter, EEntityStreamingFilterState InState);

	/** The state of a filter in a world: the last one set, or Excluded. Game thread. */
	ENTITYSTREAMING_API EEntityStreamingFilterState GetFilterState(const UWorld* InWorld, const UClass* InFilter);
}

/** The filter states of one world. Written on the game thread, read by the streaming update task. */
class FEntityStreamingFilterStates
{
public:
	/** The table of a world, created on first use. Game thread. */
	static TSharedRef<FEntityStreamingFilterStates> Get(const UWorld* InWorld);

	/** The index of a filter in this table, given on first use and never changed. Game thread. */
	int32 FindOrAddFilter(const UClass* InFilter);

	void SetState(const UClass* InFilter, EEntityStreamingFilterState InState);
	EEntityStreamingFilterState GetState(const UClass* InFilter) const;

	/**
	 * The state of a list of filter groups: the most restrictive state of the groups, where a group has the least
	 * restrictive state of its filters. Filters are given by index, group after group; InGroupEnds holds, for each group,
	 * the index in InFilterIndices one past its last filter. Included without a group; a group without a filter is Excluded.
	 */
	EEntityStreamingFilterState GetGroupsState(TConstArrayView<int32> InFilterIndices, TConstArrayView<int32> InGroupEnds) const;

	/** The names of the filters of a set that no client ever set a state for. */
	TArray<FName> GetUnsetFilters(TConstArrayView<int32> InFilterIndices) const;

	/** Changes every time a state does, so readers know when to evaluate their cells again. */
	uint32 GetGeneration() const
	{
		return Generation.load(std::memory_order_acquire);
	}

private:
	struct FFilter
	{
		// The name of the class, for messages: the class is not dereferenced after it was added.
		FName Name;
		EEntityStreamingFilterState State = EEntityStreamingFilterState::Excluded;
		bool bSet = false;
	};

	int32 FindOrAddFilterNoLock(const UClass* InFilter);

	mutable FCriticalSection Lock;
	TArray<FFilter> Filters;
	// Keyed by class address.
	TMap<const UClass*, int32> FilterIndices;
	std::atomic<uint32> Generation = 0;
};
