// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "Mass/EntityCollection.h"
#include "Algo/IsSorted.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

//----------------------------------------------------------------------//
// tests
//----------------------------------------------------------------------//
namespace UE::Mass::Test::EntityCollectionUpdate
{

struct FEntityCollectionUpdateTestBase : FEntityTestBase
{
	static constexpr int32 SubsetSize = 30;
	static constexpr int32 OverlapSize = 15;
	static constexpr int32 UniqueCount = 2 * SubsetSize - OverlapSize;

	TArray<FMassEntityHandle> FloatEntities;
	int32 EntitiesToCreate = 100;

	virtual bool SetUp() override
	{
		if (FEntityTestBase::SetUp())
		{
			EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesToCreate, FloatEntities);
			return true;
		}
		return false;
	}

	TConstArrayView<FMassEntityHandle> GetSubsetA() const
	{
		return MakeArrayView(FloatEntities.GetData(), SubsetSize);
	}

	/** Overlaps GetSubsetA() on its last OverlapSize handles. */
	TConstArrayView<FMassEntityHandle> GetOverlappingSubsetB() const
	{
		return MakeArrayView(FloatEntities.GetData() + SubsetSize - OverlapSize, SubsetSize);
	}

	/** Shares no handle with GetSubsetA(). */
	TConstArrayView<FMassEntityHandle> GetDisjointSubsetB() const
	{
		return MakeArrayView(FloatEntities.GetData() + SubsetSize, SubsetSize);
	}
};

/**
 * The merge path: both appends carry the same archetype, so ConditionallyStoreCollection must decide overlap from
 * the cached collection's ranges before merging, rather than by merging and inspecting the result.
 */
struct FDuplicatesAcrossCollectionAppends : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		FEntityCollection EntityCollection;
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetSubsetA()
			, FMassArchetypeEntityCollection::NoDuplicates));
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetOverlappingSubsetB()
			, FMassArchetypeEntityCollection::NoDuplicates));

		AITEST_EQUAL("Number of stored handles including duplicates", EntityCollection.GetEntityHandlesView().Num(), 2 * SubsetSize);

		TConstArrayView<FMassArchetypeEntityCollection> Collections = EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager);
		AITEST_EQUAL("Number of up-to-date archetype collections", Collections.Num(), 1);
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("Entities covered by the rebuilt archetype collection", Collections[0].DebugCountEntities(), UniqueCount);
#endif // WITH_MASSENTITY_DEBUG

		AITEST_TRUE("Duplicates introduced by overlapping collection appends get detected"
			, EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num(), UniqueCount);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDuplicatesAcrossCollectionAppends, "System.Mass.EntityCollection.DuplicatesAcrossCollectionAppends");

/**
 * The merge path with the matching cached collection not being the last one, so the overlap check has to find it
 * among all cached collections rather than only consult the most recently stored one.
 */
struct FDuplicatesAcrossInterleavedCollectionAppends : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 IntEntitiesCount = 10;
		TArray<FMassEntityHandle> IntEntities;
		EntityManager->BatchCreateEntities(IntsArchetype, IntEntitiesCount, IntEntities);

		FEntityCollection EntityCollection;
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetSubsetA()
			, FMassArchetypeEntityCollection::NoDuplicates));
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(IntsArchetype, IntEntities, FMassArchetypeEntityCollection::NoDuplicates));
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetOverlappingSubsetB()
			, FMassArchetypeEntityCollection::NoDuplicates));

		AITEST_EQUAL("Number of stored handles including duplicates", EntityCollection.GetEntityHandlesView().Num()
			, 2 * SubsetSize + IntEntitiesCount);

		TConstArrayView<FMassArchetypeEntityCollection> Collections = EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager);
		AITEST_EQUAL("Number of up-to-date archetype collections", Collections.Num(), 2);
#if WITH_MASSENTITY_DEBUG
		const FMassArchetypeEntityCollection* FloatsCollection = Collections.FindByPredicate([this](const FMassArchetypeEntityCollection& Collection)
			{
				return Collection.GetArchetype() == FloatsArchetype;
			});
		AITEST_NOT_NULL("Rebuilt collection of the floats archetype", FloatsCollection);
		AITEST_EQUAL("Entities covered by the rebuilt floats collection", FloatsCollection->DebugCountEntities(), UniqueCount);
#endif // WITH_MASSENTITY_DEBUG

		AITEST_TRUE("Duplicates introduced by overlapping interleaved collection appends get detected"
			, EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num()
			, UniqueCount + IntEntitiesCount);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDuplicatesAcrossInterleavedCollectionAppends, "System.Mass.EntityCollection.DuplicatesAcrossInterleavedCollectionAppends");

/**
 * The merge path with unsorted ranges on either side, which a collection built directly from ranges can carry, and keeps
 * when stored without a merge. The overlap check has to compare the actual ranges, not their order.
 */
struct FAppendsWithUnsortedRanges : FEntityCollectionUpdateTestBase
{
	static constexpr int32 RangeSize = 10;

	TConstArrayView<FMassEntityHandle> GetFloatEntities(const int32 StartIndex) const
	{
		return MakeArrayView(FloatEntities.GetData() + StartIndex, RangeSize);
	}

	FMassArchetypeEntityCollection::FEntityRangeArray MakeUnsortedRanges() const
	{
		const FMassArchetypeEntityCollection Later(FloatsArchetype, GetFloatEntities(2 * RangeSize), FMassArchetypeEntityCollection::NoDuplicates);
		const FMassArchetypeEntityCollection Earlier(FloatsArchetype, GetFloatEntities(0), FMassArchetypeEntityCollection::NoDuplicates);

		FMassArchetypeEntityCollection::FEntityRangeArray Ranges;
		Ranges.Append(Later.GetRanges().GetData(), Later.GetRanges().Num());
		Ranges.Append(Earlier.GetRanges().GetData(), Earlier.GetRanges().Num());
		return Ranges;
	}

	virtual bool InstantTest() override
	{
		AITEST_FALSE("Test ranges are unsorted", Algo::IsSorted(MakeUnsortedRanges()));

		// unsorted cached collection
		{
			FEntityCollection EntityCollection;
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, MakeUnsortedRanges()));
			AITEST_FALSE("Cached collection keeps its unsorted ranges"
				, Algo::IsSorted(EntityCollection.GetCachedPerArchetypeCollections()[0].GetRanges()));
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetFloatEntities(4 * RangeSize)
				, FMassArchetypeEntityCollection::NoDuplicates));

			AITEST_TRUE("Merging a disjoint collection into an unsorted one keeps the cache up-to-date", EntityCollection.IsUpToDate());
			AITEST_EQUAL("Disjoint collection gets merged into the unsorted one", EntityCollection.GetCachedPerArchetypeCollections().Num(), 1);
		}
		{
			FEntityCollection EntityCollection;
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, MakeUnsortedRanges()));
			AITEST_FALSE("Cached collection keeps its unsorted ranges"
				, Algo::IsSorted(EntityCollection.GetCachedPerArchetypeCollections()[0].GetRanges()));
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetFloatEntities(RangeSize / 2)
				, FMassArchetypeEntityCollection::NoDuplicates));

			AITEST_FALSE("Appending a collection overlapping an unsorted one drops the cache", EntityCollection.IsUpToDate());
			AITEST_TRUE("Duplicates introduced by overlapping an unsorted collection get detected"
				, EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
			AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num()
				, 2 * RangeSize + RangeSize / 2);
		}

		// unsorted incoming collection
		{
			FEntityCollection EntityCollection;
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetFloatEntities(4 * RangeSize)
				, FMassArchetypeEntityCollection::NoDuplicates));
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, MakeUnsortedRanges()));

			AITEST_TRUE("Merging a disjoint unsorted collection keeps the cache up-to-date", EntityCollection.IsUpToDate());
			AITEST_EQUAL("Disjoint unsorted collection gets merged", EntityCollection.GetCachedPerArchetypeCollections().Num(), 1);
		}
		{
			FEntityCollection EntityCollection;
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetFloatEntities(RangeSize / 2)
				, FMassArchetypeEntityCollection::NoDuplicates));
			EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, MakeUnsortedRanges()));

			AITEST_FALSE("Appending an unsorted collection overlapping a cached one drops the cache", EntityCollection.IsUpToDate());
			AITEST_TRUE("Duplicates introduced by an overlapping unsorted collection get detected"
				, EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
			AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num()
				, 2 * RangeSize + RangeSize / 2);
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAppendsWithUnsortedRanges, "System.Mass.EntityCollection.AppendsWithUnsortedRanges");

struct FDuplicatesAcrossHandleCollectionPairAppends : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		const TConstArrayView<FMassEntityHandle> SubsetA = GetSubsetA();
		const TConstArrayView<FMassEntityHandle> SubsetB = GetOverlappingSubsetB();

		FEntityCollection EntityCollection(SubsetA, FMassArchetypeEntityCollection(FloatsArchetype, SubsetA
			, FMassArchetypeEntityCollection::NoDuplicates));
		EntityCollection.AppendHandles(SubsetB, FMassArchetypeEntityCollection(FloatsArchetype, SubsetB
			, FMassArchetypeEntityCollection::NoDuplicates));

		AITEST_EQUAL("Number of stored handles including duplicates", EntityCollection.GetEntityHandlesView().Num(), 2 * SubsetSize);

		TConstArrayView<FMassArchetypeEntityCollection> Collections = EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager);
		AITEST_EQUAL("Number of up-to-date archetype collections", Collections.Num(), 1);
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("Entities covered by the rebuilt archetype collection", Collections[0].DebugCountEntities(), UniqueCount);
#endif // WITH_MASSENTITY_DEBUG

		AITEST_TRUE("Duplicates introduced by overlapping handle-collection appends get detected"
			, EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num(), UniqueCount);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDuplicatesAcrossHandleCollectionPairAppends, "System.Mass.EntityCollection.DuplicatesAcrossHandleCollectionPairAppends");

/**
 * The cache-dropped path: with no cached collections to compare against, an append onto a non-empty instance cannot
 * prove the incoming handles are new, so it has to assume duplicates.
 */
struct FDuplicatesAcrossDirtiedCollectionAppends : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		FEntityCollection EntityCollection;
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetSubsetA()
			, FMassArchetypeEntityCollection::NoDuplicates));
		EntityCollection.MarkDirty();
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetOverlappingSubsetB()
			, FMassArchetypeEntityCollection::NoDuplicates));

		AITEST_EQUAL("Number of stored handles including duplicates", EntityCollection.GetEntityHandlesView().Num(), 2 * SubsetSize);
		AITEST_TRUE("Duplicates introduced by appending onto a dirtied collection get detected"
			, EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num(), UniqueCount);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDuplicatesAcrossDirtiedCollectionAppends, "System.Mass.EntityCollection.DuplicatesAcrossDirtiedCollectionAppends");

/**
 * The complement of the duplicate tests: appends that provably introduce no duplicates must keep both the merged cache
 * and the cheap NoDuplicates rebuild path.
 */
struct FDisjointCollectionAppendsStayCached : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		// the later entities go first: a FoldDuplicates rebuild re-exports the handles in range order, so the stored order
		// surviving UpdateAndRemoveDuplicates is what shows the NoDuplicates mode was kept
		const TConstArrayView<FMassEntityHandle> FirstAppended = GetDisjointSubsetB();

		FEntityCollection EntityCollection;
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, FirstAppended
			, FMassArchetypeEntityCollection::NoDuplicates));
		AITEST_FALSE("Appending into an empty collection leaves nothing to fold", EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_EQUAL("Number of cached archetype collections after the first append", EntityCollection.GetCachedPerArchetypeCollections().Num(), 1);

		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, GetSubsetA()
			, FMassArchetypeEntityCollection::NoDuplicates));
		AITEST_TRUE("Merging a disjoint same-archetype collection keeps the cache up-to-date", EntityCollection.IsUpToDate());
		AITEST_EQUAL("Same-archetype collections get merged rather than accumulated", EntityCollection.GetCachedPerArchetypeCollections().Num(), 1);
		AITEST_EQUAL("Number of stored handles", EntityCollection.GetEntityHandlesView().Num(), 2 * SubsetSize);
		AITEST_FALSE("A disjoint append leaves nothing to fold", EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_TRUE("A disjoint append keeps NoDuplicates, so no rebuild reorders the stored handles"
			, EntityCollection.GetEntityHandlesView()[0] == FirstAppended[0]);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDisjointCollectionAppendsStayCached, "System.Mass.EntityCollection.DisjointCollectionAppendsStayCached");

/**
 * The stale-cache path: the entities are stored twice, but the second collection's archetype is one no cached
 * collection describes, exercising IsUpToDate's staleness detection rather than DoesMergeProduceOverlappingRanges.
 */
struct FDuplicatesAcrossArchetypeMigration : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		const TConstArrayView<FMassEntityHandle> SubsetA = GetSubsetA();

		FEntityCollection EntityCollection;
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, SubsetA, FMassArchetypeEntityCollection::NoDuplicates));

		FMassArchetypeEntityCollection MigratingCollection(FloatsArchetype, SubsetA, FMassArchetypeEntityCollection::NoDuplicates);
		EntityManager->BatchChangeFragmentCompositionForEntities(MakeArrayView(&MigratingCollection, 1)
			, FMassFragmentBitSet(FTestFragment_Int::StaticStruct()), {});

		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsIntsArchetype, SubsetA, FMassArchetypeEntityCollection::NoDuplicates));

		AITEST_EQUAL("Number of stored handles including duplicates", EntityCollection.GetEntityHandlesView().Num(), 2 * SubsetSize);

		TConstArrayView<FMassArchetypeEntityCollection> Collections = EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager);
		AITEST_EQUAL("Number of up-to-date archetype collections", Collections.Num(), 1);
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("Entities covered by the rebuilt archetype collection", Collections[0].DebugCountEntities(), SubsetSize);
#endif // WITH_MASSENTITY_DEBUG

		AITEST_TRUE("Duplicates introduced across an archetype migration get detected", EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num(), SubsetSize);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDuplicatesAcrossArchetypeMigration, "System.Mass.EntityCollection.DuplicatesAcrossArchetypeMigration");

/**
 * The version-mismatch path: the incoming collection shares its archetype with a cached one, but was built before the
 * archetype's entity order changed. The two cannot be merged, so the cache has to be dropped rather than appended to.
 */
struct FStaleSameArchetypeCollectionAppend : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		const TConstArrayView<FMassEntityHandle> SubsetA = GetSubsetA();
		const TConstArrayView<FMassEntityHandle> SubsetB = GetDisjointSubsetB();

		FMassArchetypeEntityCollection StaleCollection(FloatsArchetype, SubsetB, FMassArchetypeEntityCollection::NoDuplicates);
		// removing an entity bumps the archetype's entity order version, leaving StaleCollection behind the collection created below
		EntityManager->DestroyEntity(FloatEntities.Last());
		AITEST_FALSE("A collection created before an entity removal is out of date", StaleCollection.IsUpToDate());

		FEntityCollection EntityCollection;
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, SubsetA, FMassArchetypeEntityCollection::NoDuplicates));
		EntityCollection.AppendHandles(SubsetB, MoveTemp(StaleCollection));

		AITEST_FALSE("Appending a same-archetype collection of another version drops the cache", EntityCollection.IsUpToDate());
		AITEST_EQUAL("Number of stored handles", EntityCollection.GetEntityHandlesView().Num(), 2 * SubsetSize);

		TConstArrayView<FMassArchetypeEntityCollection> Collections = EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager);
		AITEST_EQUAL("Number of up-to-date archetype collections", Collections.Num(), 1);
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("Entities covered by the rebuilt archetype collection", Collections[0].DebugCountEntities(), 2 * SubsetSize);
#endif // WITH_MASSENTITY_DEBUG

		AITEST_FALSE("Disjoint handles leave nothing to fold", EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FStaleSameArchetypeCollectionAppend, "System.Mass.EntityCollection.StaleSameArchetypeCollectionAppend");

/**
 * An out-of-date incoming collection whose archetype no cached collection describes: the entities it was built for have
 * since moved to the archetype already cached, so it must not be stored as if it described new entities.
 */
struct FStaleCollectionAcrossArchetypeMigration : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		const TConstArrayView<FMassEntityHandle> SubsetA = GetSubsetA();

		FMassArchetypeEntityCollection StaleCollection(FloatsArchetype, SubsetA, FMassArchetypeEntityCollection::NoDuplicates);
		FMassArchetypeEntityCollection MigratingCollection(FloatsArchetype, SubsetA, FMassArchetypeEntityCollection::NoDuplicates);
		EntityManager->BatchChangeFragmentCompositionForEntities(MakeArrayView(&MigratingCollection, 1)
			, FMassFragmentBitSet(FTestFragment_Int::StaticStruct()), {});
		AITEST_FALSE("A collection created before its entities migrated is out of date", StaleCollection.IsUpToDate());

		FEntityCollection EntityCollection;
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsIntsArchetype, SubsetA, FMassArchetypeEntityCollection::NoDuplicates));
		EntityCollection.AppendHandles(SubsetA, MoveTemp(StaleCollection));

		AITEST_FALSE("Appending an out-of-date collection drops the cache", EntityCollection.IsUpToDate());
		AITEST_EQUAL("Number of stored handles including duplicates", EntityCollection.GetEntityHandlesView().Num(), 2 * SubsetSize);
		AITEST_TRUE("Duplicates introduced alongside an out-of-date collection get detected"
			, EntityCollection.UpdateAndRemoveDuplicates(*EntityManager));
		AITEST_EQUAL("Number of stored handles after duplicate removal", EntityCollection.GetEntityHandlesView().Num(), SubsetSize);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FStaleCollectionAcrossArchetypeMigration, "System.Mass.EntityCollection.StaleCollectionAcrossArchetypeMigration");

struct FAllHandlesDead : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		FEntityCollection EntityCollection(FloatEntities);

		AITEST_EQUAL("Number of archetype collections while entities are alive"
			, EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager).Num(), 1);

		EntityManager->BatchDestroyEntities(FloatEntities);

		AITEST_TRUE("Rebuilding after destroying all referenced entities yields no archetype collections"
			, EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager).IsEmpty());
		AITEST_TRUE("Collection converges once the rebuild proved all handles dead", EntityCollection.IsUpToDate());
		AITEST_EQUAL("Stored handles are retained", EntityCollection.GetEntityHandlesView().Num(), FloatEntities.Num());

		// the empty cache still covers every stored handle, so it can vouch that the live entities are new
		TArray<FMassEntityHandle> LiveEntities;
		EntityManager->BatchCreateEntities(FloatsArchetype, SubsetSize, LiveEntities);
		EntityCollection.AppendCollection(FMassArchetypeEntityCollection(FloatsArchetype, LiveEntities
			, FMassArchetypeEntityCollection::NoDuplicates));
		AITEST_TRUE("Appending live entities next to dead ones keeps the cache up-to-date", EntityCollection.IsUpToDate());
		AITEST_EQUAL("Live entities' collection gets cached", EntityCollection.GetCachedPerArchetypeCollections().Num(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAllHandlesDead, "System.Mass.EntityCollection.AllHandlesDead");

struct FMarkDirtyOnEmpty : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		FEntityCollection EntityCollection;
		EntityCollection.MarkDirty();
		AITEST_TRUE("Dirtying an empty collection leaves it up-to-date", EntityCollection.IsUpToDate());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FMarkDirtyOnEmpty, "System.Mass.EntityCollection.MarkDirtyOnEmpty");

struct FSomeHandlesDead : FEntityCollectionUpdateTestBase
{
	virtual bool InstantTest() override
	{
		FEntityCollection EntityCollection(FloatEntities);

		AITEST_EQUAL("Number of archetype collections while entities are alive"
			, EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager).Num(), 1);

		const int32 SurvivorsCount = FloatEntities.Num() - SubsetSize;
		EntityManager->BatchDestroyEntities(MakeArrayView(FloatEntities.GetData() + SurvivorsCount, SubsetSize));

		TConstArrayView<FMassArchetypeEntityCollection> Collections = EntityCollection.GetUpToDatePerArchetypeCollections(*EntityManager);
		AITEST_EQUAL("Number of archetype collections after destroying some of the referenced entities", Collections.Num(), 1);
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("Dead entities are dropped from the rebuilt archetype collection", Collections[0].DebugCountEntities(), SurvivorsCount);
#endif // WITH_MASSENTITY_DEBUG
		AITEST_TRUE("Collection is up-to-date after the rebuild", EntityCollection.IsUpToDate());
		AITEST_EQUAL("Stored handles are retained, dead ones included", EntityCollection.GetEntityHandlesView().Num(), FloatEntities.Num());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSomeHandlesDead, "System.Mass.EntityCollection.SomeHandlesDead");

}

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
