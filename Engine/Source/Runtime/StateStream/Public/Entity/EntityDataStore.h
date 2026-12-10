// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.

#include "Containers/PartitionedSparseArray.h"
#include "Entity/EntityComponentUtils.h"
#include "Entity/EntityTickUpdates.h"
#include "StateStreamManager.h"
#include "StateStreamTypeId.h"

namespace UE::StateStream::Private
{
	/** The id partition entities of a source type and mobility are minted in: a source's static and dynamic entities apart */
	inline int32 GetEntityPartition(const int32 SourceTypeId, const EEntityMobility Mobility)
	{
		return SourceTypeId * 2 + (Mobility == EEntityMobility::Dynamic ? 1 : 0);
	}

	/** The source type of an id partition (see GetEntityPartition) */
	inline int32 GetPartitionSourceType(const int32 Partition)
	{
		return Partition >> 1;
	}

	/** Typed entity store: the producer adds and frees entities, the consumer only reads them */
	template<typename EntityType>
	struct TEntityDataStore
	{
		TEntityDataStore();

		/** Get the entity state given an entity index */
		const EntityType& GetEntityState(const int32 EntityIndex) const;

		/** Return the number of entities */
		int32 NumEntities() const;

		/** Check if the entity index is valid */
		bool IsValidIndex(const int32 EntityIndex) const;

		/** Free the entities deleted on a tick the consumer can no longer reach. Producer only. */
		void RemoveDeletedEntities(const FPow2ChunkedArray<int32>& DeletedEntities, const uint32 TickIndex);

		/** The creation and deletion ticks of an entity, grown to cover it. Lock-free once grown, so threads creating
		 *  entities in parallel only serialize on growth. */
		FEntityLifeTicks& GetLifeTicks(const uint32 EntityIndex);

		/** The creation and deletion ticks of an entity, or none when never grown to cover it */
		FEntityLifeTicks FindLifeTicks(const uint32 EntityIndex) const;

		/** Per entity index: covered for every entity created, and kept with the index once freed (its next life resets it) */
		FLifeTickArray LifeTicks;

		/** Serializes the growth of LifeTicks: its entries are read and written lock-free */
		UE::FMutex LifeLock;

		/** Entity state holding per entity data. Ids are minted in chunks partitioned by source type and mobility (see
		 *  GetEntityPartition): the entity's source type is a property of its id (which chunk it was allocated from),
		 *  established at AddEntityData and immutable - GetPartition(Index) reads it lock-free from per-chunk metadata. */
		TPartitionedSparseArray<EntityType> EntityState;
	};

	template<typename EntityType>
	TEntityDataStore<EntityType>::TEntityDataStore()
		: EntityState()
	{
	}

	template<typename EntityType>
	const EntityType& TEntityDataStore<EntityType>::GetEntityState(const int32 EntityIndex) const
	{
		static EntityType EmptyData;
		return EntityState.IsValidIndex(EntityIndex) ? EntityState[EntityIndex] : EmptyData;
	}

	template<typename EntityType>
	int32 TEntityDataStore<EntityType>::NumEntities() const
	{
		return EntityState.Num();
	}

	template<typename EntityType>
	bool TEntityDataStore<EntityType>::IsValidIndex(const int32 EntityIndex) const
	{
		return EntityState.IsValidIndex(EntityIndex);
	}

	template<typename EntityType>
	FEntityLifeTicks& TEntityDataStore<EntityType>::GetLifeTicks(const uint32 EntityIndex)
	{
		if (FEntityLifeTicks* EntityLifeTicks = LifeTicks.GetPtr(EntityIndex))
		{
			return *EntityLifeTicks;
		}
		// To the end of the entity's bucket, so entities created in order take the lock once per bucket
		UE::TUniqueLock Lock(LifeLock);
		const uint32 BucketIndex = LifeTicks.GetBucketIndex(EntityIndex);
		LifeTicks.GrowToNumConstructed(LifeTicks.GetBucketStart(BucketIndex) + LifeTicks.GetBucketSize(BucketIndex), FEntityLifeTicks());
		return LifeTicks[EntityIndex];
	}

	template<typename EntityType>
	FEntityLifeTicks TEntityDataStore<EntityType>::FindLifeTicks(const uint32 EntityIndex) const
	{
		return LifeTicks.GetOr(EntityIndex, FEntityLifeTicks());
	}

	template<typename EntityType>
	void TEntityDataStore<EntityType>::RemoveDeletedEntities(const FPow2ChunkedArray<int32>& DeletedEntities, const uint32 TickIndex)
	{
		// The consumer has moved past the retired tick and dropped its deleted entities from its own entity set, so
		// nothing reads their slots any more.
		if (CanDebugStateStream())
		{
			DeletedEntities.ForEachElement([this, TickIndex](const int32 EntityIndex)
			{
				if (EntityState.IsValidIndex(EntityIndex) && CanDebugEntity<EntityType>(EntityIndex))
				{
					UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][Tick=%u]-Deleting entity data",
						EntityType::DebugName, EntityIndex, TickIndex);
				}
			});
		}
		EntityState.RemoveAtBatch(static_cast<int32>(DeletedEntities.Num()), [&DeletedEntities](const int32 DeletedIndex)
		{
			return static_cast<uint32>(DeletedEntities[static_cast<uint32>(DeletedIndex)]);
		});
	}
}
