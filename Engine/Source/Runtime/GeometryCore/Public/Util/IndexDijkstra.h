// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// General Dijkstra traversal for arbitrary graphs.
// See Parameterization/MeshDijkstra.h and IncrementalMeshDijkstra.h for more featureful mesh-specific Dijkstra implementations.

#pragma once

#include "Algo/Heapify.h"
#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/ContainersFwd.h"
#include "Containers/Map.h"
#include "Math/NumericLimits.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"

#include <type_traits>

namespace UE
{
namespace Geometry
{

/** Queue entry for MultiSourceDijkstra */
struct FDijkstraCostEntry
{
	double Cost = TNumericLimits<double>::Max();
	int32 Index = INDEX_NONE;

	bool operator<(const FDijkstraCostEntry& Other) const
	{
		return Cost < Other.Cost;
	}
};

/**
 * Sparse storage for cases where Dijkstra will only see a small subset of the input index space.
 * Intended to be derived-from as needed (but not virtual). Redefine OnRelaxed to carry additional per-index data through.
 */
struct FDijkstraSparseStore
{
	struct FEntry
	{
		double Cost = TNumericLimits<double>::Max();
		bool bFinalized = false;
	};
	TMap<int32, FEntry> Entries;

	/** Discard the last search, keeping allocated memory. Redefine to also clear any derived per-index data. */
	void Reset()
	{
		Entries.Reset();
	}

	double GetBest(int32 Index) const
	{
		const FEntry* Found = Entries.Find(Index);
		return Found ? Found->Cost : TNumericLimits<double>::Max();
	}

	bool IsFinalized(int32 Index) const
	{
		const FEntry* Found = Entries.Find(Index);
		return Found && Found->bFinalized;
	}

	/** @return true if index was not finalized and NewCost was cheaper */
	bool TryRelax(int32 Index, double NewCost)
	{
		FEntry& Entry = Entries.FindOrAdd(Index);
		if (Entry.bFinalized || NewCost >= Entry.Cost)
		{
			return false;
		}
		Entry.Cost = NewCost;
		return true;
	}

	/** @return true if the index can be finalized at this cost, i.e. is not already finalized and has no cheaper cost */
	bool TryFinalize(int32 Index, double Cost)
	{
		FEntry* Entry = Entries.Find(Index);
		if (!Entry || Entry->bFinalized || Cost > Entry->Cost)
		{
			return false;
		}
		Entry->bFinalized = true;
		return true;
	}

	/** Redefine as-needed, e.g. to carry additional data through traversal. */
	void OnRelaxed(int32 FromIndex, int32 ToIndex)
	{
	}
};

/**
 * Dense storage for cases where Dijkstra will traverse a larger fraction of input index space.
 * Intended to be derived-from as needed (but not virtual). Redefine OnRelaxed to carry additional per-index data through.
 *
 * Reached indices are tracked for cheaper Reset()/re-use when searches do not reach the full space.
 *
 * All indices passed in must be in [0, IndexBound).
 */
struct FDijkstraDenseStore
{
	explicit FDijkstraDenseStore(int32 IndexBound)
	{
		BestCost.Init(TNumericLimits<double>::Max(), IndexBound);
		Finalized.Init(false, IndexBound);
	}

	/** Indices the search has reached since the last Reset */
	TArrayView<const int32> GetReached() const
	{
		return Reached;
	}

	/** Discard the last search, keeping allocated memory. Redefine to also clear any derived per-index data. */
	void Reset()
	{
		for (int32 Index : Reached)
		{
			BestCost[Index] = TNumericLimits<double>::Max();
			Finalized[Index] = false;
		}
		Reached.Reset();
	}

	double GetBest(int32 Index) const
	{
		return BestCost[Index];
	}

	bool IsFinalized(int32 Index) const
	{
		return Finalized[Index];
	}

	/** @return true if index was not finalized and NewCost was cheaper */
	bool TryRelax(int32 Index, double NewCost)
	{
		double& Cost = BestCost[Index];
		if (Finalized[Index] || NewCost >= Cost)
		{
			return false;
		}
		if (Cost == TNumericLimits<double>::Max())
		{
			Reached.Add(Index);
		}
		Cost = NewCost;
		return true;
	}

	/** @return true if the index can be finalized at this cost, i.e. is not already finalized and has no cheaper cost */
	bool TryFinalize(int32 Index, double Cost)
	{
		const double Best = BestCost[Index];
		if (Finalized[Index] || Best == TNumericLimits<double>::Max() || Cost > Best)
		{
			return false;
		}
		Finalized[Index] = true;
		return true;
	}

	/** Redefine as-needed, e.g. to carry additional data through traversal. */
	void OnRelaxed(int32 FromIndex, int32 ToIndex)
	{
	}

private:
	TArray<double> BestCost;
	TBitArray<> Finalized;
	TArray<int32> Reached;
};

/**
 * Dijkstra over an implicit graph of integer indices, with neighbors supplied by the caller.
 *
 * @param Store Container to track traversal, derived from (or implementing the interface of) one of the FDijkstra*Store structs above. Must be newly constructed or Reset.
 * @param Seeds Initial indices and costs. Note: Duplicate seeds on the same index are ok; the lowest cost wins.
 * @param MaxCost Maximum index cost to explore, inclusive.
 * @param EnumerateNeighborsFn Called as EnumerateNeighborsFn(Index, RelaxFn). Must call RelaxFn(NeighborIndex, StepCost) once per neighbor. Step costs must be non-negative.
 * @param OnFinalizedFn Called once per reached index, in non-decreasing cost order. Must return void, or bool; return false to stop the search.
 */
template<typename CostStoreType, typename EnumerateNeighborsFnType, typename OnFinalizedFnType>
void MultiSourceDijkstra(CostStoreType& Store, TConstArrayView<TPair<int32, double>> Seeds, double MaxCost,
	EnumerateNeighborsFnType&& EnumerateNeighborsFn, OnFinalizedFnType&& OnFinalizedFn)
{
	using OnFinalizedResultType = std::decay_t<decltype(OnFinalizedFn(int32(0), 0.0))>;
	constexpr bool bCanStopEarly = std::is_same_v<OnFinalizedResultType, bool>;
	static_assert(bCanStopEarly || std::is_void_v<OnFinalizedResultType>, "OnFinalizedFn must return void, or bool to stop the search early.");

	TArray<FDijkstraCostEntry> Heap;
	Heap.Reserve(Seeds.Num());
	for (const TPair<int32, double>& Seed : Seeds)
	{
		if (Seed.Value <= MaxCost && Store.TryRelax(Seed.Key, Seed.Value))
		{
			// ok that this can add multiple seeds on a given key to the heap; they'll be ignored as stale when traversed below
			Heap.Add(FDijkstraCostEntry{ Seed.Value, Seed.Key });
		}
	}
	Algo::Heapify(Heap);

	while (!Heap.IsEmpty())
	{
		Algo::HeapPop(Heap);
		FDijkstraCostEntry Top = Heap.Pop(EAllowShrinking::No);
		if (!Store.TryFinalize(Top.Index, Top.Cost))
		{
			continue; // stale heap entry
		}
		if constexpr (bCanStopEarly)
		{
			if (!OnFinalizedFn(Top.Index, Top.Cost))
			{
				return;
			}
		}
		else
		{
			OnFinalizedFn(Top.Index, Top.Cost);
		}

		EnumerateNeighborsFn(Top.Index,
			[&Store, &Heap, &Top, MaxCost](int32 NeighborIndex, double StepCost)
			{
				checkSlow(StepCost >= 0.0);
				const double NextCost = Top.Cost + StepCost;
				if (NextCost <= MaxCost && Store.TryRelax(NeighborIndex, NextCost))
				{
					Store.OnRelaxed(Top.Index, NeighborIndex);
					Heap.Add(FDijkstraCostEntry{ NextCost, NeighborIndex });
					Algo::HeapPush(Heap);
				}
			});
	}
}


} // end namespace UE::Geometry
} // end namespace UE
