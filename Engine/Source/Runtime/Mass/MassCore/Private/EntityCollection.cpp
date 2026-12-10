// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityCollection.h"
#include "Mass/EntityUtils.h"
#include "Algo/IsSorted.h"

namespace UE::Mass
{
	//-----------------------------------------------------------------------------
	// FEntityCollection
	//-----------------------------------------------------------------------------
	FEntityCollection::FEntityCollection(FMassArchetypeEntityCollection&& InEntityCollection)
	{
		AppendCollection(Forward<FMassArchetypeEntityCollection>(InEntityCollection));
	}

	FEntityCollection::FEntityCollection(const FMassArchetypeEntityCollection& InEntityCollection)
	{
		AppendCollection(InEntityCollection);
	}

	FEntityCollection::FEntityCollection(const TConstArrayView<FMassEntityHandle> InEntityHandles)
		: EntityHandles(InEntityHandles)
		, bCollectionsCoverHandles(InEntityHandles.IsEmpty())
	{
	}

	FEntityCollection::FEntityCollection(const TConstArrayView<FMassEntityHandle> InEntityHandles, FMassArchetypeEntityCollection&& InEntityCollection)
		: EntityHandles(InEntityHandles)
	{
		CachedCollections.Add(Forward<FMassArchetypeEntityCollection>(InEntityCollection));
	}

	bool FEntityCollection::DoesMergeProduceOverlappingRanges(FMassArchetypeEntityCollection::FConstEntityRangeArrayView RangesA
		, FMassArchetypeEntityCollection::FConstEntityRangeArrayView RangesB)
	{
		// a collection emplaced without a merge keeps the range order it was built with, and BatchMoveEntitiesToAnotherArchetype
		// can emit out-of-order ranges, so an unsorted input gets sorted into a copy rather than treated as overlapping
		FMassArchetypeEntityCollection::FEntityRangeArray SortedCopyA;
		if (Algo::IsSorted(RangesA) == false)
		{
			SortedCopyA.Append(RangesA.GetData(), RangesA.Num());
			SortedCopyA.Sort();
			RangesA = SortedCopyA;
		}
		FMassArchetypeEntityCollection::FEntityRangeArray SortedCopyB;
		if (Algo::IsSorted(RangesB) == false)
		{
			SortedCopyB.Append(RangesB.GetData(), RangesB.Num());
			SortedCopyB.Sort();
			RangesB = SortedCopyB;
		}

		// walking the two sorted inputs in merge order visits the same adjacent pairs DoesContainOverlappingRanges would
		// visit in the sorted merge result. Ranges comparing equal overlap by definition, so which way such ties break
		// does not change the answer.
		int32 IndexA = 0;
		int32 IndexB = 0;
		const FMassArchetypeEntityCollection::FArchetypeEntityRange* PreviousRange = nullptr;

		while (IndexA < RangesA.Num() || IndexB < RangesB.Num())
		{
			const FMassArchetypeEntityCollection::FArchetypeEntityRange& NextRange
				= (IndexB == RangesB.Num() || (IndexA < RangesA.Num() && RangesA[IndexA] < RangesB[IndexB]))
					? RangesA[IndexA++]
					: RangesB[IndexB++];

			if (PreviousRange && PreviousRange->IsOverlapping(NextRange))
			{
				return true;
			}
			PreviousRange = &NextRange;
		}

		return false;
	}

	void FEntityCollection::ConditionallyUpdate(const FMassEntityManager& EntityManager) const
	{
		if (DropCachedCollectionsIfStale() == false)
		{
			ensureMsgf(CachedCollections.IsEmpty(), TEXT("Failing IsUpToDate test should result in clearing out the cached collections"));
			Utils::CreateEntityCollections(EntityManager, EntityHandles
				, CollectionCreationDuplicatesHandling
				, CachedCollections);

			bCollectionsCoverHandles = true;
		}
	}

	void FEntityCollection::AppendHandles(TConstArrayView<FMassEntityHandle> Handles)
	{
		EntityHandles.Append(Handles);
		MarkDirty();
		CollectionCreationDuplicatesHandling = FMassArchetypeEntityCollection::FoldDuplicates;
	}

	void FEntityCollection::AppendHandles(TConstArrayView<FMassEntityHandle> Handles, FMassArchetypeEntityCollection&& InEntityCollection)
	{
		const bool bWasEmpty = EntityHandles.IsEmpty();
		EntityHandles.Append(Handles);
		ConditionallyStoreCollection(bWasEmpty, Forward<FMassArchetypeEntityCollection>(InEntityCollection));
	}

	void FEntityCollection::AppendHandles(TArray<FMassEntityHandle>&& Handles)
	{
		EntityHandles.Append(Forward<TArray<FMassEntityHandle>>(Handles));
		MarkDirty();
		CollectionCreationDuplicatesHandling = FMassArchetypeEntityCollection::FoldDuplicates;
	}

	void FEntityCollection::AddHandle(FMassEntityHandle Handle)
	{
		EntityHandles.Emplace(Handle);
		MarkDirty();
		CollectionCreationDuplicatesHandling = FMassArchetypeEntityCollection::FoldDuplicates;
	}

	bool FEntityCollection::UpdateAndRemoveDuplicates(const FMassEntityManager& EntityManager, bool bForceOperation)
	{
		const int32 StartingHandlesCount = EntityHandles.Num();
		if (bForceOperation || CollectionCreationDuplicatesHandling == FMassArchetypeEntityCollection::FoldDuplicates)
		{
			CachedCollections.Reset();

			Utils::CreateEntityCollections(EntityManager, EntityHandles
				, FMassArchetypeEntityCollection::FoldDuplicates
				, CachedCollections);

			EntityHandles.Reset();
			for (const FMassArchetypeEntityCollection& Collection : CachedCollections)
			{
				Collection.ExportEntityHandles(EntityHandles);
			}

			CollectionCreationDuplicatesHandling = FMassArchetypeEntityCollection::NoDuplicates;
			bCollectionsCoverHandles = true;

			ensureMsgf(EntityHandles.Num() <= StartingHandlesCount, TEXT("We don't expect to gain new handles"));
		}
		return StartingHandlesCount != EntityHandles.Num();
	}

	bool FEntityCollection::IsUpToDate() const
	{
		return DropCachedCollectionsIfStale();
	}

	bool FEntityCollection::DropCachedCollectionsIfStale() const
	{
		if (!ensureMsgf(!(EntityHandles.IsEmpty() && CachedCollections.IsEmpty() == false)
			, TEXT("Unexpected development. We don't expect to have cached collections without any stored handles")))
		{
			CachedCollections.Reset();
			bCollectionsCoverHandles = true;
			return false;
		}

		if (bCollectionsCoverHandles == false)
		{
			CachedCollections.Reset();
			return false;
		}

		for (const FMassArchetypeEntityCollection& Collection : GetCachedPerArchetypeCollections())
		{
			if (Collection.IsUpToDate() == false)
			{
				CachedCollections.Reset();
				bCollectionsCoverHandles = false;
				return false;
			}
		}
		return true;
	}
} // namespace UE::Mass