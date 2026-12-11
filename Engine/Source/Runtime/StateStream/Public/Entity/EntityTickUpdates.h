// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// HEADER_UNIT_SKIP - Internal to EntityStateStream.h (include that header instead; these siblings rely on its include order)
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.
// What each tick wrote (FProducerTickUpdates: the values themselves, by value page), and the tick the producer publishes
// (TProducerPublishedTick). What the writer threads write in the open tick: WriterTickData.h.

#include "Containers/Array.h"
#include "Containers/ChunkedBitArray.h"
#include "Containers/ValuePageView.h"
#include "Containers/Pow2ChunkedArray.h"
#include "CoreTypes.h"
#include "Entity/EntityStreamConstants.h"
#include "StateStreamDefinitions.h"
#include "StateStreamInterface.h"
#include "Templates/Function.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"

#include <atomic>

namespace UE::StateStream::Private
{
	static_assert(FChunkedBitArray::BitsPerWord == ValuePageSize && WordBits == ValuePageSize, "A value page's entities are one word of entity bits");

	/** The ticks that created and deleted an entity, 0 for none */
	struct FEntityLifeTicks
	{
		/** Index of the tick that created the entity */
		uint32 CreationTick = 0;

		/** Index of the tick that deleted the entity, 0 while it lives */
		uint32 DeletionTick = 0;
	};

	/** Per entity, its life ticks: read per entity by the spawns and the close, so its bucket table is inline */
	using FLifeTickArray = FPow2ChunkedArray<FEntityLifeTicks, Pow2BucketCount>;

	/** A user tag triggered on an entity */
	struct FEntityTagEvent
	{
		/** Id from GetTagTypeId */
		int32 TagId = INDEX_NONE;

		/** The entity tagged */
		int32 EntityIndex = INDEX_NONE;
	};

	/** One component's values in one tick, by value page in TTickComponentState, in page order: the pages the tick touched, as
	 *  of it. Made as the tick closes. Immutable once published. */
	struct FTickBaseState
	{
		virtual ~FTickBaseState() = default;

		/** Empty for reuse, keeping about the capacity recent uses needed */
		virtual void ResetForReuse() = 0;

		/** Bytes of the entity lists and values */
		virtual uint64 GetAllocatedSize() const = 0;

		/** The values of GetAllocatedSize */
		virtual uint64 GetValueSize() const = 0;

		/** Set in Bits, which covers them, the entities it holds a value of. Single writer of Bits. */
		virtual void OrEntityBits(FChunkedBitArray& Bits) const = 0;

		/** Whether it holds no page: a pooled tick's state the component wrote nothing in */
		virtual bool IsEmpty() const = 0;

		/** Number of values written */
		int32 NumValues = 0;

		/** Number of entities this tick added the component to: they had no value of it before (see TTickComponentState::FTickValuePage) */
		int32 NumAddedValues = 0;
	};

	/** What one tick changed */
	struct FProducerTickUpdates
	{
		/** Sizes the component table, so a component's values are found by its type id */
		FProducerTickUpdates();

		/** The values of a component type, or null when the tick holds no page of it */
		const FTickBaseState* FindComponentValues(const uint32 ComponentTypeId) const;

		/** Empty every list for a pooled tick, keeping about the capacity its last use needed */
		STATESTREAM_API void ResetForReuse();

		/** Bytes allocated for the lists and values, including capacity kept from earlier uses of a pooled tick */
		STATESTREAM_API uint64 GetAllocatedSize() const;

		/** The part of GetAllocatedSize held per entity: the lists of created, deleted and tagged entities, not the values */
		STATESTREAM_API uint64 GetEntitySize() const;

		/** Whether a pooled tick would keep memory for its next use: its components' values, its lists' capacity */
		STATESTREAM_API bool HasReusedMemory() const;

		/** Per component type id up to the highest one the tick closed, kept with its capacity when the tick is pooled. Filled
		 *  on the producer thread when the tick closes: empty for a stream holding no component. */
		TArray<TUniquePtr<FTickBaseState>> TickComponents;

		/** Entities created on the tick, appended lock-free */
		FPow2ChunkedArray<int32> CreatedEntities;

		/** Entities deleted on the tick, appended lock-free */
		FPow2ChunkedArray<int32> DeletedEntities;

		/** User tags triggered on the tick, appended lock-free. A tag triggered twice on an entity is listed twice. */
		FPow2ChunkedArray<FEntityTagEvent> TaggedEntities;

		/** A join tick lists every page holding values, each as of the tick, so a consumer proxy may start from it rather than
		 *  from the stream's first tick (see TEntityConsumerProxy::SetPublishedTick): JoinEntities are then the entities live
		 *  as of the tick, its deletions not taken in yet. Null on another tick. */
		TUniquePtr<FChunkedBitArray> JoinEntities;
		bool bIsJoinTick = false;
	};

	/** The retained ticks' updates by the low bits of their tick index: tick indices are consecutive, and the ring holds a
	 *  power of two of slots, at least as many as the ticks after RetiredIndex, so no two share a slot. The producer and each
	 *  consumer own one, filled by their own thread with the ticks they have seen: the producer as it opens and retires ticks,
	 *  a consumer as it takes them in. */
	struct FRetainedTickRing
	{
		/** Name a tick's updates, the ring grown to the ticks after RetiredIndex up to it, those named moved to their slots */
		void SetTickUpdates(const uint32 TickIndex, const FProducerTickUpdates* TickUpdates);

		/** A named tick's updates */
		FORCEINLINE const FProducerTickUpdates& GetTickUpdates(const uint32 TickIndex) const;

		uint64 GetAllocatedSize() const
		{
			return TickSlots.GetAllocatedSize();
		}

		/** The newest retired tick: the slots of the ticks up to it are stale. The producer's moves as it retires ticks; a
		 *  consumer's comes with each tick it takes in. */
		uint32 RetiredIndex = 0;

	private:
		/** Per slot, the updates of the tick it names */
		TArray<const FProducerTickUpdates*> TickSlots;
	};

	/** What a component's close reads of the stream: the entities' life ticks and valid bits, to check the entities its writes
	 *  gave a first value */
	struct FTickCloseContext
	{
		/** The entities' creation and deletion ticks */
		FLifeTickArray& LifeTicks;

		/** The stream's entities (see FComponentWriteContext::ValidEntities) */
		const FChunkedBitArray& ValidEntities;

		/** The closing tick */
		uint32 TickIndex = 0;

		/** Whether an earlier tick deleted entities its retirement did not free yet: else none of the entities is deleted, but
		 *  by the closing tick */
		bool bHasRetainedDeletions = false;

		/** A join tick: every page holding values is listed (see FProducerTickUpdates::bIsJoinTick) */
		bool bListsAllPages = false;

		/** See GetLogPageCloses, 0 when the entity type is not logged. FindPartition: an entity's id partition (see
		 *  GetEntityPartition), set while logging. */
		int32 LogPageCloses = 0;
		TFunction<int32(int32)> FindPartition;
	};

	/** State stream tick to store snapshots of the entity components data in time. Published to the
	 *  consumer as its FStateStreamTick base (IProducerProxy::CloseCurrentTick / IConsumerProxy::SetPublishedTick). */
	template<typename EntityType>
	struct TProducerPublishedTick : public FStateStreamTick
	{
		/** What this tick changed. Reset when the tick is pooled. */
		FProducerTickUpdates TickUpdates;

		/** The newest retired tick when this one closed: a consumer taking this tick in no longer names the ticks up to it */
		uint32 RetiredIndex = 0;

		/** Previous state stream tick. Owning, so the producer's newest tick keeps the whole chain alive. */
		TRefCountPtr<TProducerPublishedTick> PreviousTick = nullptr;

		/** Next state stream tick. Not owning, so the chain has no refcount cycle; kept alive by its own successor or the newest tick. */
		TProducerPublishedTick* NextTick = nullptr;
	};

	/** The tick a lerp toward Tick starts from: the newest one before Tick's time. Ticks closed by several seals in
	 *  one frame share a time, so this is not Tick->PreviousTick then. Null when no older time is retained: the walk stops
	 *  at OldestTick, whose PrevTick the producer may be unlinking. Null too when the walk reaches a tick that rewinds the clock. */
	template<typename TickType>
	TickType* FindLerpStartTick(TickType* Tick, const TickType* OldestTick);

	/** The tick a frame at Time interpolates toward, from NewestTick back: the first one at or after Time, clamped to OldestTick
	 *  when Time precedes it, and the newest of the ticks sharing its time (several seals in one frame close several ticks at its
	 *  time). A frame on a tick's time lands on that tick, every value as written, not on the next one at factor 0, where the
	 *  values that snap would already show the next tick's. Never past OldestTick, whose PrevTick the producer may be unlinking. NextTick is set before a tick is published,
	 *  so it is read up to NewestTick only. Never past a tick that rewinds the clock either: a time before it lands on it. */
	template<typename TickType>
	TickType* FindKeyframeTick(TickType* NewestTick, const TickType* OldestTick, const StateStreamTime Time);

	//~ FProducerTickUpdates

	inline FProducerTickUpdates::FProducerTickUpdates() = default;

	inline const FTickBaseState* FProducerTickUpdates::FindComponentValues(const uint32 ComponentTypeId) const
	{
		const FTickBaseState* ComponentValues = ComponentTypeId < static_cast<uint32>(TickComponents.Num()) ? TickComponents[ComponentTypeId].Get() : nullptr;
		return (ComponentValues && !ComponentValues->IsEmpty()) ? ComponentValues : nullptr;
	}

	//~ FRetainedTickRing

	inline void FRetainedTickRing::SetTickUpdates(const uint32 TickIndex, const FProducerTickUpdates* TickUpdates)
	{
		const uint32 NumNamedTicks = TickIndex - RetiredIndex;
		if (NumNamedTicks > static_cast<uint32>(TickSlots.Num()))
		{
			TArray<const FProducerTickUpdates*> OldSlots = MoveTemp(TickSlots);
			TickSlots.SetNumZeroed(static_cast<int32>(FMath::RoundUpToPowerOfTwo(FMath::Max<uint32>(NumNamedTicks, 4))));
			for (uint32 NamedIndex = RetiredIndex + 1; !OldSlots.IsEmpty() && NamedIndex < TickIndex; ++NamedIndex)
			{
				TickSlots[NamedIndex & (TickSlots.Num() - 1)] = OldSlots[NamedIndex & (OldSlots.Num() - 1)];
			}
		}
		TickSlots[TickIndex & (TickSlots.Num() - 1)] = TickUpdates;
	}

	FORCEINLINE const FProducerTickUpdates& FRetainedTickRing::GetTickUpdates(const uint32 TickIndex) const
	{
		const FProducerTickUpdates* TickUpdates = TickSlots[TickIndex & (TickSlots.Num() - 1)];
		checkSlow(TickUpdates);
		return *TickUpdates;
	}

	//~ Helpers

	template<typename TickType>
	TickType* FindKeyframeTick(TickType* NewestTick, const TickType* OldestTick, const StateStreamTime Time)
	{
		// Never back past a tick that rewinds the clock: the ticks before it are on the old timeline
		TickType* Tick = NewestTick;
		while (Tick != OldestTick && !Tick->bRewindsClock && Tick->PreviousTick && Tick->PreviousTick->TickTime >= Time)
		{
			Tick = Tick->PreviousTick.GetReference();
		}
		while (Tick != NewestTick && Tick->NextTick->TickTime == Tick->TickTime)
		{
			Tick = Tick->NextTick;
		}
		return Tick;
	}

	template<typename TickType>
	TickType* FindLerpStartTick(TickType* Tick, const TickType* OldestTick)
	{
		const StateStreamTime TickTime = Tick ? Tick->TickTime : 0;
		while (Tick && Tick != OldestTick && Tick->PreviousTick)
		{
			// The tick before a rewind is on the old timeline: nothing to blend from
			if (Tick->bRewindsClock)
			{
				return nullptr;
			}
			TickType* PrevTick = Tick->PreviousTick.GetReference();
			if (PrevTick->TickTime != TickTime)
			{
				return PrevTick;
			}
			Tick = PrevTick;
		}
		return nullptr;
	}
}
