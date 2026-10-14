// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.

#include "Containers/PartitionedSparseArray.h"
#include "Entity/EntityComponentAccessor.h"
#include "Entity/EntityComponentUtils.h"
#include "StateStreamInterface.h"
#include "StateStreamManager.h"
#include "Templates/RefCounting.h"

#include <atomic>

namespace UE::StateStream::Private
{
	/** State stream tick to store snapshots of the entity components data in time. Published to the
	 *  consumer as its FStateStreamTick base (IProducerProxy::CloseCurrentTick / IConsumerProxy::SetPublishedTick). */
	template<typename EntityType>
	struct FProducerTick : public FStateStreamTick
	{
		/** Topology of the stored game components/tags */
		FEntityAccessor EntityAccessor;

		/** Previous state stream tick. Owning, so the producer's newest tick keeps the whole chain alive. */
		TRefCountPtr<FProducerTick> PrevTick = nullptr;

		/** Next state stream tick. Not owning, so the chain has no refcount cycle; kept alive by its own successor or the newest tick. */
		FProducerTick* NextTick = nullptr;

		/** Set on the producer thread when its lane fused past this tick: writes after TickTime sit in a tick
		 *  that is still open, so a consumer may run ahead of this one and holds at it. Reset on reuse. */
		std::atomic<bool> bFusedPast = false;
	};

	/** The tick a lerp toward Tick starts from: the newest one before Tick's time. Ticks closed by several seals in
	 *  one frame share a time, so this is not Tick->PrevTick then. Null when no older time is retained: the walk stops
	 *  at OldestTick, whose PrevTick the producer may be unlinking. */
	template<typename TickType>
	TickType* FindLerpStartTick(TickType* Tick, const TickType* OldestTick)
	{
		const StateStreamTime TickTime = Tick ? Tick->TickTime : 0;
		while (Tick && Tick != OldestTick && Tick->PrevTick)
		{
			TickType* PrevTick = Tick->PrevTick.GetReference();
			if (PrevTick->TickTime != TickTime)
			{
				return PrevTick;
			}
			Tick = PrevTick;
		}
		return nullptr;
	}

	/** Typed entity store: the producer adds and frees entities, the consumer only reads them */
	template<typename EntityType>
	struct TEntityArray
	{
		TEntityArray() : EntityState() {}

		/** Get the entity state given an entity index */
		const EntityType& GetEntityState(const int32 EntityIndex) const
		{ 
			static EntityType EmptyData;
			return EntityState.IsValidIndex(EntityIndex) ? EntityState[EntityIndex] : EmptyData;
		}
		
		/** Return the number of entities */
		int32 NumEntities() const { return EntityState.Num(); };
		
		/** Check if the entity index is valid */
		bool IsValidIndex(const int32 EntityIndex) const { return EntityState.IsValidIndex(EntityIndex); };
		
		/** Free the entities deleted on a tick the consumer can no longer reach. Producer only. */
		void RemoveDeletedEntities(const FEntityAccessor& RetiredAccessor, const int32 TickIndex);
		
		/** Entity state holding per entity data. Ids are minted in SOURCE-PARTITIONED chunks: the entity's
		 *  source type is a property of its id (which chunk it was allocated from), established at
		 *  AddEntityData and immutable - GetPartition(Index) reads it lock-free from per-chunk metadata.
		 *  This replaces the former per-entity SourceTypes array (and its GT-side-channel write). */
		TPartitionedSparseArray<EntityType> EntityState;
	};

	template <typename EntityType>
	void TEntityArray<EntityType>::RemoveDeletedEntities(const FEntityAccessor& RetiredAccessor, const int32 TickIndex)
	{
		// Entities deleted on the retired tick carry its (transient) Deleted tag. The consumer has moved past
		// that tick and dropped them from its own entity set, so nothing reads their slots any more.
		for (auto It = RetiredAccessor.EntityTag(EEntityTagType::Deleted).IterateSetBits(); It; ++It)
		{
			const int32 EntityIndex = It.GetIndex();
			if (EntityState.IsValidIndex(EntityIndex))
			{
				EntityState.RemoveAt(EntityIndex);

				if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
				{
					UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][Tick=%d]-Deleting entity data",
							EntityType::DebugName, EntityIndex, TickIndex);
				}
			}
		}
	}
}
