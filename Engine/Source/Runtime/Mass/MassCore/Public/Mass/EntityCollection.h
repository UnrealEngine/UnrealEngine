// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Mass/EntityHandle.h"
#include "Mass/ArchetypeTypes.h"

#define UE_API MASSCORE_API

namespace UE::Mass
{
	/**
	 * Type represents a collection of arbitrary EntityHandles. Under the hood the type stores also
	 * an array of FMassArchetypeEntityCollection instances. These cached collections can be tested for
	 * being up to date, and re-created on demand, based on stored entity handles.
	 *
	 * The type is intended to be used to collect entities available through different means: individual
	 * handles, handle arrays and or FMassArchetypeEntityCollection instances. Such accumulated handles
	 * can at any moment be turned into an array of up-to-date FMassArchetypeEntityCollection instance,
	 * which in turn is how entity sets are provided to MassEntityManager's batched API.
	 *
	 * The biggest win while using this type is that the user doesn't have to worry about FMassArchetypeEntityCollection
	 * instances going out of date (which happens whenever the target archetype is touched in a way that
	 * changes internal entity indices). The type automatically updates the collections and caches the result.
	 */
	struct FEntityCollection
	{
		FEntityCollection() = default;

		/**
		 * The following constructor are equivalent to using the default constructor and subsequently
		 * calling AppendCollection or AppendHandles.
		 */
		UE_API explicit FEntityCollection(FMassArchetypeEntityCollection&& InEntityCollection);
		UE_API explicit FEntityCollection(const FMassArchetypeEntityCollection& InEntityCollection);
		UE_API explicit FEntityCollection(const TConstArrayView<FMassEntityHandle> InEntityHandles);
		UE_API FEntityCollection(const TConstArrayView<FMassEntityHandle> InEntityHandles, FMassArchetypeEntityCollection&& InEntityCollection);

		//-----------------------------------------------------------------------------
		// mutating API
		//-----------------------------------------------------------------------------
		/**
		 * Appends Handles to stored EntityHandles. Results in marking cached FMassArchetypeEntityCollection as dirty.
		 */
		UE_API void AppendHandles(TConstArrayView<FMassEntityHandle> Handles);

		/**
		 * Appends Handles to stored EntityHandles.
		 * The second parameter is relevant if, at the moment of calling, the cached FMassArchetypeEntityCollection instances
		 * are in sync with stored entity handles (meaning all entities stored in EntityHandles are also captured by one of
		 * FMassArchetypeEntityCollection). If that's the case then the InEntityCollection gets stored along with
		 * existing collections. Otherwise, InEntityCollection will be ignored.
		 * Should InEntityCollection be out of date or describe entities already stored, the cached collections are dropped instead and the
		 * resulting duplicates get folded out by the next rebuild.
		 */
		UE_API void AppendHandles(TConstArrayView<FMassEntityHandle> Handles, FMassArchetypeEntityCollection&& InEntityCollection);

		/**
		 * Appends Handles to stored EntityHandles. Results in marking cached FMassArchetypeEntityCollection as dirty.
		 */
		UE_API void AppendHandles(TArray<FMassEntityHandle>&& Handles);

		/**
		 * Appends the Handle to stored EntityHandles. Results in marking cached FMassArchetypeEntityCollection as dirty.
		 */
		UE_API void AddHandle(FMassEntityHandle Handle);

		/**
		 * Based on the provided FMassArchetypeEntityCollection creates an array of entity handles and stores them.
		 * If up to this point the cached FMassArchetypeEntityCollection-s are consistent with stored EntityHandles
		 * then InEntityCollection gets stored as well, and stored collections are not marked as dirty.
		 * Should InEntityCollection describe entities already stored, the cached collections are dropped instead and the
		 * resulting duplicates get folded out by the next rebuild.
		 */
		template<typename T> requires std::is_same_v<typename TDecay<T>::Type, FMassArchetypeEntityCollection>
		void AppendCollection(T&& InEntityCollection)
		{
			if (UNLIKELY(InEntityCollection.IsEmpty()))
			{
				return;
			}

			const bool bWasEmpty = EntityHandles.IsEmpty();
			if (InEntityCollection.ExportEntityHandles(EntityHandles))
			{
				ConditionallyStoreCollection(bWasEmpty, Forward<T>(InEntityCollection));
			}
		}

		/**
		 * Results in duplicate handles being removed from EntityHandles, the cached collections being up-to-date
		 * and CollectionCreationDuplicatesHandling being set to FMassArchetypeEntityCollection::NoDuplicates
		 *
		 * @param bForceOperation by default the entity handles will be re-exported only if
		 *	CollectionCreationDuplicatesHandling == FMassArchetypeEntityCollection::FoldDuplicates
		 *	(which means we cannot rule out that there are duplicates). Using bForceOperation = true
		 *	will perform the operation regardless.
		 *
		 * @return whether any duplicates were detected
		 */
		UE_API bool UpdateAndRemoveDuplicates(const FMassEntityManager& EntityManager, bool bForceOperation = false);

		//-----------------------------------------------------------------------------
		// state-querying API
		//-----------------------------------------------------------------------------
		void MarkDirty()
		{
			CachedCollections.Reset();
			bCollectionsCoverHandles = EntityHandles.IsEmpty();
		}

		bool IsEmpty() const
		{
			ensureMsgf(!(EntityHandles.Num() == 0 && CachedCollections.Num() != 0), TEXT("Stored entity array is empty while there are stored collections. This is unexpected."));
			return EntityHandles.IsEmpty();
		}

		/**
		 * Checks if cached collection data is up to date
		 * If CachedCollections are not up-to-date we reset them to cache the information (and make the subsequent tests cheaper)
		 * Note that, depending on the contents, the test might be non-trivial. Use responsibly.
		 */
		UE_API bool IsUpToDate() const;

		//-----------------------------------------------------------------------------
		// data reading API
		//-----------------------------------------------------------------------------
		TConstArrayView<FMassEntityHandle> GetEntityHandlesView() const
		{
			return EntityHandles;
		}

		/**
		 * Retrieves the view to current contents of CachedCollections, which may be out of date.
		 * If you need valid, up-to-date collections call GetUpToDatePerArchetypeCollections instead.
		 */
		TConstArrayView<FMassArchetypeEntityCollection> GetCachedPerArchetypeCollections() const
		{
			return CachedCollections;
		}

		/**
		 * Fetches up-to-date FMassArchetypeEntityCollection instances matching stored
		 * entity handles.
		 */
		TConstArrayView<FMassArchetypeEntityCollection> GetUpToDatePerArchetypeCollections(const FMassEntityManager& EntityManager) const
		{
			ConditionallyUpdate(EntityManager);
			return CachedCollections;
		}

		/**
		 * Updates cached archetype collections and returns the container with move semantics
		 */
		TArray<FMassArchetypeEntityCollection> ConsumeArchetypeCollections(const FMassEntityManager& EntityManager) &&
		{
			ConditionallyUpdate(EntityManager);
			bCollectionsCoverHandles = false;
			return MoveTemp(CachedCollections);
		}

	private:
		template<typename T> requires std::is_same_v<typename TDecay<T>::Type, FMassArchetypeEntityCollection>
		void ConditionallyStoreCollection(const bool bWasEmpty, T&& InEntityCollection)
		{
			// any cached collection still present below is up to date for its archetype
			DropCachedCollectionsIfStale();

			// if there was no previous data, or the cached collections cover every stored handle.
			// an out-of-date incoming collection describes past archetype membership, so it can neither be stored nor compared against
			if ((bWasEmpty || bCollectionsCoverHandles) && InEntityCollection.IsUpToDate())
			{
				// an entity belongs to exactly one archetype, so with both sides up to date only a cached collection built for the
				// incoming archetype can already describe any of the incoming entities.
				const FMassArchetypeHandle IncomingArchetype = InEntityCollection.GetArchetype();
				FMassArchetypeEntityCollection* SameArchetypeCollection = CachedCollections.FindByPredicate(
					[&IncomingArchetype](const FMassArchetypeEntityCollection& Element)
					{
						return Element.GetArchetype() == IncomingArchetype;
					});

				if (SameArchetypeCollection == nullptr)
				{
					CachedCollections.Emplace(Forward<T>(InEntityCollection));
					bCollectionsCoverHandles = true;
					return;
				}

				// both collections are up to date, so sharing the archetype implies sharing its version, which Append requires.
				// two such collections describe the same entity only if their ranges overlap, and Append asserts
				// non-overlap only under DO_GUARD_SLOW rather than reporting it, so the ranges must be proven disjoint before merging.
				if (DoesMergeProduceOverlappingRanges(SameArchetypeCollection->GetRanges(), InEntityCollection.GetRanges()) == false)
				{
					SameArchetypeCollection->Append(Forward<T>(InEntityCollection));
					bCollectionsCoverHandles = true;
					return;
				}
			}

			// reached whenever the incoming handles cannot be proven new, so the cache is dropped here and the next
			// ConditionallyUpdate rebuilds it with FoldDuplicates.
			CollectionCreationDuplicatesHandling = FMassArchetypeEntityCollection::FoldDuplicates;
			MarkDirty();
		}

		/**
		 * Tests whether merging the two given range arrays would produce a collection covering some entity twice, without
		 * performing the merge. The inputs need not be sorted: FMassArchetypeEntityCollection only sorts its ranges when
		 * Append merges into a non-empty receiver, so an unsorted input is sorted into a temporary copy first.
		 * @return The answer FMassArchetypeEntityCollection::DoesContainOverlappingRanges would give for the sorted merged array.
		 */
		static UE_API bool DoesMergeProduceOverlappingRanges(FMassArchetypeEntityCollection::FConstEntityRangeArrayView RangesA
			, FMassArchetypeEntityCollection::FConstEntityRangeArrayView RangesB);

		/**
		 * Resets CachedCollections if they do not cover every stored handle or any of them is out of date.
		 * @return Whether the cached collections were up to date, and so were kept.
		 */
		UE_API bool DropCachedCollectionsIfStale() const;

		UE_API void ConditionallyUpdate(const FMassEntityManager& EntityManager) const;

		/**
		 * these are the entities represented by given instance of FEntityCollection.
		 * EntityHandles are the authority, source of truth regarding the contents
		 */
		TArray<FMassEntityHandle> EntityHandles;

		/**
		 * Cached per-archetype collections of entities. Can go our of date due to
		 * operations performed on this FEntityCollection instance (in this case we
		 * reset cached CachedCollections) or due to the stored entities being moved
		 * between archetypes.
		 */
		mutable TArray<FMassArchetypeEntityCollection> CachedCollections;

		/**
		 * Stores information whether we can expect duplicates in EntityHandles when building CachedCollections
		 */
		FMassArchetypeEntityCollection::EDuplicatesHandling CollectionCreationDuplicatesHandling = FMassArchetypeEntityCollection::NoDuplicates;

		/**
		 * Whether CachedCollections describes every handle in EntityHandles. Emptiness of the two containers cannot stand
		 * in for this: a rebuild that finds every stored handle dead legitimately produces no collections while still
		 * covering every handle. Orthogonal to per-archetype validity, which IsUpToDate tracks separately.
		 */
		mutable bool bCollectionsCoverHandles = true;
	};
} // namespace UE::Mass

#undef UE_API
