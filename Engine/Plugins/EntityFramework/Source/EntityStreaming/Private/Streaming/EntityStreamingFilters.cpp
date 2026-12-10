// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/EntityStreamingFilters.h"
#include "Engine/World.h"
#include "EntityStreamingLog.h"
#include "Misc/ScopeLock.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::EntityStreaming::Private
{
	// One table per world that set or read a filter state. Game thread only.
	static TMap<TWeakObjectPtr<const UWorld>, TSharedRef<FEntityStreamingFilterStates>> GFilterStates;

	static const TCHAR* FilterStateName(EEntityStreamingFilterState InState)
	{
		switch (InState)
		{
		case EEntityStreamingFilterState::Excluded: return TEXT("Excluded");
		case EEntityStreamingFilterState::LoadOnly: return TEXT("LoadOnly");
		case EEntityStreamingFilterState::Included: return TEXT("Included");
		}
		return TEXT("?");
	}
}

TSharedRef<FEntityStreamingFilterStates> FEntityStreamingFilterStates::Get(const UWorld* InWorld)
{
	using namespace UE::EntityStreaming::Private;
	check(IsInGameThread());

	if (const TSharedRef<FEntityStreamingFilterStates>* Existing = GFilterStates.Find(InWorld))
	{
		return *Existing;
	}

	// Worlds come and go (every PIE session is a new one): drop the tables of the worlds that are gone.
	for (auto It = GFilterStates.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	return GFilterStates.Add(InWorld, MakeShared<FEntityStreamingFilterStates>());
}

int32 FEntityStreamingFilterStates::FindOrAddFilterNoLock(const UClass* InFilter)
{
	if (const int32* Index = FilterIndices.Find(InFilter))
	{
		return *Index;
	}
	const int32 Index = Filters.Add({ .Name = InFilter->GetFName() });
	FilterIndices.Add(InFilter, Index);
	return Index;
}

int32 FEntityStreamingFilterStates::FindOrAddFilter(const UClass* InFilter)
{
	FScopeLock ScopeLock(&Lock);
	return FindOrAddFilterNoLock(InFilter);
}

void FEntityStreamingFilterStates::SetState(const UClass* InFilter, EEntityStreamingFilterState InState)
{
	FScopeLock ScopeLock(&Lock);
	FFilter& Filter = Filters[FindOrAddFilterNoLock(InFilter)];
	if (!Filter.bSet || Filter.State != InState)
	{
		Filter.bSet = true;
		Filter.State = InState;
		Generation.fetch_add(1, std::memory_order_release);
	}
}

EEntityStreamingFilterState FEntityStreamingFilterStates::GetState(const UClass* InFilter) const
{
	FScopeLock ScopeLock(&Lock);
	const int32* Index = FilterIndices.Find(InFilter);
	return Index ? Filters[*Index].State : EEntityStreamingFilterState::Excluded;
}

EEntityStreamingFilterState FEntityStreamingFilterStates::GetGroupsState(TConstArrayView<int32> InFilterIndices, TConstArrayView<int32> InGroupEnds) const
{
	FScopeLock ScopeLock(&Lock);
	EEntityStreamingFilterState MinState = EEntityStreamingFilterState::Included;
	int32 GroupStart = 0;
	for (int32 GroupEnd : InGroupEnds)
	{
		EEntityStreamingFilterState GroupState = EEntityStreamingFilterState::Excluded;
		for (int32 Index = GroupStart; Index < GroupEnd; Index++)
		{
			GroupState = FMath::Max(GroupState, Filters[InFilterIndices[Index]].State);
		}
		MinState = FMath::Min(MinState, GroupState);
		GroupStart = GroupEnd;
	}
	return MinState;
}

TArray<FName> FEntityStreamingFilterStates::GetUnsetFilters(TConstArrayView<int32> InFilterIndices) const
{
	FScopeLock ScopeLock(&Lock);
	TArray<FName> UnsetFilters;
	for (int32 FilterIndex : InFilterIndices)
	{
		if (!Filters[FilterIndex].bSet)
		{
			UnsetFilters.AddUnique(Filters[FilterIndex].Name);
		}
	}
	return UnsetFilters;
}

void UE::EntityStreaming::SetFilterState(const UWorld* InWorld, const UClass* InFilter, EEntityStreamingFilterState InState)
{
	if (InWorld && InFilter)
	{
		UE_LOGF(LogEntityStreaming, Verbose, "Streaming filter '%ls' is %ls in world '%ls'", *InFilter->GetName(), UE::EntityStreaming::Private::FilterStateName(InState), *InWorld->GetName());
		FEntityStreamingFilterStates::Get(InWorld)->SetState(InFilter, InState);
	}
}

EEntityStreamingFilterState UE::EntityStreaming::GetFilterState(const UWorld* InWorld, const UClass* InFilter)
{
	return InWorld && InFilter ? FEntityStreamingFilterStates::Get(InWorld)->GetState(InFilter) : EEntityStreamingFilterState::Excluded;
}
