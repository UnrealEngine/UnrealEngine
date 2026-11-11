// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header
// directly. TConsumerProxy: the render-thread entry points (interpolation, queries, GC).

#include "Entity/EntityComponentUtils.h"
#include "Entity/EntityComponentAccessor.h"
#include "Entity/EntityStreamHandle.h"
#include "Entity/EntityDataArray.h"
#include "Entity/ComponentDataArray.h"
#include "Math/NumericLimits.h"
#include "Containers/Array.h"
#include "Containers/PublishOncePtr.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::StateStream::Private
{
	/** Consumer side of an entity stream: interpolates each frame's tick window into the data queries read. */
	template<typename EntityType>
	struct TConsumerProxy final : public IConsumerProxy
	{
		TConsumerProxy(TEntityStateStream<EntityType>& InputStream, uint32 InConsumerTypeId)
		:	StateStream(InputStream)
		,	ConsumerTypeId(InConsumerTypeId)
		{
			// Presized so InterpolateFrameData never reallocates while the producer registers components
			ConsumerComponents.SetNumZeroed(TEntityStateStream<EntityType>::MaxComponentTypes);
			InterpolatedComponentIds.PadToNum(TEntityStateStream<EntityType>::MaxComponentTypes);
		}

		/** Owned by the stream and handed out by reference: a copy would split the consumer state */
		TConsumerProxy(const TConsumerProxy&) = delete;
		TConsumerProxy& operator=(const TConsumerProxy&) = delete;
		
		/** Get the number of stored components given a component type */
		template<typename ComponentType>
		int32 NumStoredComponents() const;
		
		/** Get the number of modified entities given a component type */
		template<typename ComponentType>
		int32 NumDirtyComponents() const;
		
		/** Get the number of valid entities given a component type */
		template<typename ComponentType>
		int32 NumValidComponents() const;
		
		/** Get the number of valid entities given a component type */
		int32 NumValidEntities() const;
		
		/** Get the number of dirty entities given a component type */
		int32 NumDirtyEntities() const;
		
		/** Get the render time */
		StateStreamTime GetInterpolatedTime() const {return InterpolatedTime;}

		/** Index of the oldest tick this proxy retains, published after each GarbageCollectData. Any thread. */
		virtual uint32 GetOldestRetainedTickIndex() const override { return OldestRetainedTickIndex.load(std::memory_order_acquire); }

		/** Stop holding back the producer's reclaim for good. Only once this proxy's consumer is gone: its next
		 *  GarbageCollectData would lower the watermark again. */
		void Retire() { OldestRetainedTickIndex.store(MAX_uint32, std::memory_order_release); }

		/** Get one of the consumer-owned ticks, null until the first published tick is adopted */
		template<EComponentTickType TickType>
		const TRefCountPtr<FProducerTick<EntityType>>& GetConsumerTick() const
		{
			static_assert(TickType == EComponentTickType::Published || TickType == EComponentTickType::Interpolated || TickType == EComponentTickType::Oldest,
				"The consumer owns the Published, Interpolated and Oldest ticks, the producer proxy the others");
			if constexpr (TickType == EComponentTickType::Published)
			{
				return PublishedTick;
			}
			else if constexpr (TickType == EComponentTickType::Interpolated)
			{
				return InterpolatedTick;
			}
			else
			{
				return OldestTick;
			}
		}
		
		/** Consume a system function */
		template<typename ComponentType, typename FunctionType>
		void QueryComponents(const FunctionType& SystemFunction, const bool bDirtyData = true);
		
		/** Execute all the render functions */
		virtual void ExecuteRegisteredSystems() override;
		
		/** Query valid entities */
		template<typename FunctionType>
		void QueryValidEntities(const FunctionType& SystemFunction);
		
		/** Query dirty entities */
		template<typename FunctionType>
		void QueryDirtyEntities(const FunctionType& SystemFunction);
		
		/** Interpolate at AbsoluteTime every component this frame has not interpolated yet */
		virtual void InterpolateFrameData(StateStreamTime AbsoluteTime) override;

		/** Interpolate only ComponentType ahead of the rest of the frame, which then skips it.
		 *  AbsoluteTime must match every other interpolation of this stream in the frame. */
		template<typename ComponentType>
		void InterpolateComponentData(StateStreamTime AbsoluteTime);

		/** Clean the components/entities not used anymore, and end the frame's interpolation */
		virtual void GarbageCollectData() override;

		/** Adopt the newest tick the producer published to this consumer */
		virtual void SetPublishedTick(const TRefCountPtr<FStateStreamTick>& Tick) override
		{
			PublishedTick = static_cast<FProducerTick<EntityType>*>(Tick.GetReference());
			if (!OldestTick && PublishedTick)
			{
				// Walk to the chain start with no time check: the first window must see every Created tag
				OldestTick = PublishedTick;
				while (OldestTick->PrevTick)
				{
					OldestTick = OldestTick->PrevTick;
				}
				// Tick indices start at 1, so a later start means another proxy let the producer free Created
				// tags this one will never see. Late join is unsupported: consumers must attach before reclaim.
				ensureMsgf(OldestTick->TickIndex == 1,
					TEXT("[%s] Consumer proxy joined at tick %u after the producer reclaimed older ticks"),
					EntityType::DebugName, OldestTick->TickIndex);
			}
		}
		
		/** Extract the const components given a type */
		template <typename ComponentType>
		const TComponentArray<EntityType,ComponentType>* GetComponentArray() const;
		
		/** Get the const component data */
		template<typename ComponentType>
		const ComponentType& GetComponentData(const int32 EntityIndex) const;
		
		/** Enqueue a destroy command for a given entity. 
		 * For debugging purpose while we still have the resource 
		 * allocation and primitive info creatio  in render commands */
		void EnqueueDeleteCommand(const int32 EntityIndex);

		/** Enqueue a create command for a given entity. 
		 * For debugging purpose while we still have the resource 
		 * allocation and primitive info creatio  in render commands  */
		void EnqueueCreateCommand(const int32 EntityIndex);
		
		/** Check if the component data existsand is valid*/
		template<typename ComponentType>
		bool HasValidComponent(const int32 EntityIndex) const;
		
		/** Check if the component data exists and is dirty */
		template<typename ComponentType>
		bool HasDirtyComponent(const int32 EntityIndex) const;
		
		/** Source type (partition) the entity was created with */
		int32 GetSourceType(const int32 EntityIndex) const;

		/** Query entities created in the (LastTickIndex, InterpolatedTick] window. The
		 *  lambda is invoked with (const EntityType& EntityData, int32 EntityIndex). Backed by the
		 *  render accessor's Created tag, unioned each interpolation from the per-tick Created tags. */
		template<typename FunctionType>
		void QueryCreatedEntities(const FunctionType& SystemFunction);

		/** Query entities deleted in the (LastTickIndex, InterpolatedTick] window. The
		 *  lambda is invoked with (const EntityType& EntityData, int32 EntityIndex). Backed by the
		 *  render accessor's Deleted tag, unioned each interpolation from the per-tick Deleted tags. */
		template<typename FunctionType>
		void QueryDeletedEntities(const FunctionType& SystemFunction);

		/** Query entities with TagType triggered (TriggerTagData) in the (LastTickIndex, InterpolatedTick]
		 *  window, each trigger seen once. Lambda: (const EntityType& EntityData, int32 EntityIndex). */
		template<typename TagType, typename FunctionType>
		void QueryTaggedEntities(const FunctionType& SystemFunction);

		/** True if TagType was triggered on the entity within the current render window */
		template<typename TagType>
		bool HasTaggedEntity(const int32 EntityIndex) const;

		/** True if a tick in the (LastTickIndex, InterpolatedTick] window tagged the entity Created. Use inside
		 *  QueryDeletedEntities to coalesce entities added and removed within one render frame. */
		bool HasCreatedEntity(const int32 EntityIndex) const;

		/** True if a tick in the (LastTickIndex, InterpolatedTick] window tagged the entity Deleted. Use inside
		 *  QueryCreatedEntities to coalesce entities added and removed within one render frame. */
		bool HasDeletedEntity(const int32 EntityIndex) const;
		
		/** True if the given entity has been dirtied by any component updates or by being created/deleted*/
		bool HasDirtyEntity(const int32 EntityIndex) const;

		/** Iterate over the entities matching a compile-time filter expression (see UE::StateStream::Filter).
		 *  The filter is evaluated to a single per-entity mask, intersected with the alive-entity set, then
		 *  iterated. SystemFunction signature:
		 *      (const EntityType& EntityData, int32 EntityIndex, const TComponentIterator<EntityType>& Iterator) */
		template<typename FilterType, typename FunctionType>
		void QueryFilteredEntities(const FilterType& InFilter, const FunctionType& SystemFunction) const;

		/** Get the stored per-entity mask for a component id + mask type, or nullptr if absent. */
		const FChunkedBitArray* GetComponentTagPtr(const int32 ComponentId, const EComponentTagType TagType) const;

		/** Set of entities alive as of the interpolated tick (see ConsumerEntities). */
		const FChunkedBitArray& GetValidItems() const;

		/** Per-entity tag (Dirty / Created / Deleted) refreshed each interpolation. */
		const FChunkedBitArray& GetEntityTag(const EEntityTagType TagType) const;

		/** Tolerant per-entity tag access by id (built-in or dynamic); nullptr when absent this frame. */
		const FChunkedBitArray* GetEntityTagPtr(const int32 TagId) const;

		/** OR the given source partition's id range into Out, word-aligned (chunk == 64 ids == one word).
		 *  Used by Filter::Source; includes freed-but-still-bound slots - intersect with GetValidItems. */
		void BuildSourceTag(const int32 SourceTypeId, FChunkedBitArray& Out) const;


	private :
		/** Move the tick window and its one-shot entity events to AbsoluteTime, once per frame: a second
		 *  window in the same frame would be empty and drop the first one's events. */
		void AdvanceFrameWindow(StateStreamTime AbsoluteTime);

		/** Interpolate one component to the frame's window, once per frame */
		void InterpolateComponent(int32 ComponentId);

		/** State stream the proxy is linked to */
		TEntityStateStream<EntityType>& StateStream;

		/** Consumer type this proxy interpolates for, which picks the registered systems it runs */
		const uint32 ConsumerTypeId;

		/** Newest published tick, the latest one interpolation may reach */
		TRefCountPtr<FProducerTick<EntityType>> PublishedTick;

		/** Tick the last interpolation moved toward, lerping from FindLerpStartTick: the newest tick before its time */
		TRefCountPtr<FProducerTick<EntityType>> InterpolatedTick;

		/** Oldest retained tick, seeded by SetPublishedTick and advanced by GarbageCollectData */
		TRefCountPtr<FProducerTick<EntityType>> OldestTick;

		/** OldestTick's index, the only state the consumer writes back. The producer reclaims every tick below
		 *  the oldest across proxies and unlinks its PrevTick, which the consumer never reads. */
		std::atomic<uint32> OldestRetainedTickIndex = 0;

		/** Time of the last interpolation */
		StateStreamTime InterpolatedTime = 0;

		/** Index of the interpolated tick before the last interpolation, the lower bound of the event window */
		uint32 LastTickIndex = 0;

		/** Set by AdvanceFrameWindow and InterpolateComponent, cleared by GarbageCollectData */
		bool bIsWindowAdvanced = false;
		FChunkedBitArray InterpolatedComponentIds;

		/** Time the frame's window was advanced to, before the fused-tick clamp */
		StateStreamTime WindowRequestedTime = 0;

		/** Interpolated topology. Its transient tags hold the union of the (LastTickIndex, InterpolatedTick] window. */
		FEntityAccessor EntityAccessor;

		/** Entities whose creation was interpolated and whose deletion tick is not retired yet. Stands in for the
		 *  store's valid bits, which the producer clears when it frees a slot the consumer already let go of. */
		FChunkedBitArray ConsumerEntities;

		/** Entities the consumer was told about by render commands, checked against the tick window */
		TArray<int32> DeleteCommands;
		TArray<int32> CreateCommands;

		/** Interpolated component data, indexed by component TypeId */
		TArray<TPublishOncePtr<TComponentInterface<EntityType>>> ConsumerComponents;
	};
	
	template<typename EntityType>
	template<typename ComponentType>
	int32 TConsumerProxy<EntityType>::NumStoredComponents() const
	{
		const TComponentArray<EntityType,ComponentType>* ComponentArray = GetComponentArray<ComponentType>();
		return ComponentArray ? ComponentArray->ComponentState.GetUsedCount() : 0;
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	int32 TConsumerProxy<EntityType>::NumDirtyComponents() const 
	{
		if(EntityAccessor.IsComponentValid(TComponentArray<EntityType,ComponentType>::TypeId))
		{
			return ConsumerEntities.NumSetBitsInAnd(EntityAccessor.ComponentTags[
				static_cast<uint8>(EComponentTagType::Dirty)][TComponentArray<EntityType,ComponentType>::TypeId]);
		}
		return 0;
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	int32 TConsumerProxy<EntityType>::NumValidComponents() const 
	{
		if(EntityAccessor.IsComponentValid(TComponentArray<EntityType,ComponentType>::TypeId))
		{
			return ConsumerEntities.NumSetBitsInAnd(EntityAccessor.ComponentTags[
				static_cast<uint8>(EComponentTagType::Valid)][TComponentArray<EntityType,ComponentType>::TypeId]);
		}
		return 0;
	}
	
	template<typename EntityType>
	int32 TConsumerProxy<EntityType>::NumValidEntities() const
	{
		return ConsumerEntities.NumSetBits();
	}
	
	template<typename EntityType>
	int32 TConsumerProxy<EntityType>::NumDirtyEntities() const
	{
		return GetEntityTag(EEntityTagType::Dirty).NumSetBits();
	}
	
	template<typename EntityType>
	void TConsumerProxy<EntityType>::BuildSourceTag(const int32 SourceTypeId, FChunkedBitArray& Out) const
	{
		// Lock-free: NumChunks is monotonic; a chunk's binding is published before any of its ids.
		const TPartitionedSparseArray<EntityType>& EntityState = StateStream.ProducerProxy.GetStreamEntities().EntityState;
		for (int32 ChunkIndex = 0, NumChunks = EntityState.NumChunks(); ChunkIndex < NumChunks; ++ChunkIndex)
		{
			if (EntityState.GetChunkPartition(ChunkIndex) == SourceTypeId)
			{
				Out.SetWord(ChunkIndex, ~0ull);
			}
		}
	}

	template<typename EntityType>
	int32 TConsumerProxy<EntityType>::GetSourceType(const int32 EntityIndex) const
	{
		// Lock-free, pure: the source is a property of the entity id - the partition of the chunk it was
		// minted from, bound before the id was published. Unbound/out-of-range reads as 0 (no source).
		const int32 Partition = StateStream.ProducerProxy.GetStreamEntities().EntityState.GetPartition(static_cast<uint32>(EntityIndex));
		return Partition != INDEX_NONE ? Partition : 0;
	}
	
	template<typename EntityType>
	template<typename ComponentType, typename FunctionType>
	void TConsumerProxy<EntityType>::QueryComponents(const FunctionType& SystemFunction, const bool bDirtyData)
	{
		if (const TComponentArray<EntityType,ComponentType>* ComponentArray = GetComponentArray<ComponentType>())
		{
			static const int32 ComponentId = TComponentArray<EntityType,ComponentType>::TypeId;
			if(EntityAccessor.IsComponentValid(ComponentId))
			{
				// Walked read-only, so the callback may query this proxy again and parallel readers do not collide
				const FChunkedBitArray& ValidTag = EntityAccessor.ComponentTags[static_cast<uint8>(EComponentTagType::Valid)][ComponentId];
				const FChunkedBitArray* DirtyTag = bDirtyData
					? &EntityAccessor.ComponentTags[static_cast<uint8>(EComponentTagType::Dirty)][ComponentId]
					: nullptr;
				ConsumerEntities.ForEachSetBitInAnd(ValidTag, DirtyTag, [this, ComponentArray, &SystemFunction](int32 EntityIndex)
				{
					// Hide entity component data from its deletion tick onward. The render accessor's
					// (windowed) Deleted tag flags entities deleted as of the render tick; the lifecycle
					// signals themselves are exposed via QueryCreated/DeletedEntities.
					if (!EntityAccessor.HasEntityTag(EEntityTagType::Deleted, EntityIndex))
					{
						SystemFunction(StateStream.ProducerProxy.GetStreamEntities().EntityState[EntityIndex],
							ComponentArray->GetComponentData(EntityIndex, EntityAccessor), EntityIndex);
					}
				});
			}
		}
	}
	
	template<typename EntityType>
	template<typename FunctionType>
	void TConsumerProxy<EntityType>::QueryValidEntities(const FunctionType& SystemFunction)
	{
		for (auto It = ConsumerEntities.IterateSetBits(); It; ++It)
		{
			const int32 EntityIndex = It.GetIndex();
			SystemFunction(StateStream.ProducerProxy.GetStreamEntities().EntityState[EntityIndex], EntityIndex);
		}
	}
	
	template<typename EntityType>
	template<typename FunctionType>
	void TConsumerProxy<EntityType>::QueryDirtyEntities(const FunctionType& SystemFunction)
	{
		// Lock-free: iterates the pointer-stable Dirty mask (see the StreamEntities concurrency model).
		for (auto It = GetEntityTag(EEntityTagType::Dirty).IterateSetBits(); It; ++It)
		{
			const int32 EntityIndex = It.GetIndex();
			SystemFunction(StateStream.ProducerProxy.GetStreamEntities().EntityState[EntityIndex], EntityIndex);
		}
	}

	template<typename EntityType>
	template<typename FunctionType>
	void TConsumerProxy<EntityType>::QueryCreatedEntities(const FunctionType& SystemFunction)
	{
		// Lock-free: iterates the pointer-stable Created mask, which already encodes the
		// (LastTickIndex, InterpolatedTick] window (filled during interpolation). See the StreamEntities concurrency model.
		for (auto It = GetEntityTag(EEntityTagType::Created).IterateSetBits(); It; ++It)
		{
			const int32 EntityIndex = It.GetIndex();
			SystemFunction(StateStream.ProducerProxy.GetStreamEntities().EntityState[EntityIndex], EntityIndex);
		}
	}

	template<typename EntityType>
	template<typename FunctionType>
	void TConsumerProxy<EntityType>::QueryDeletedEntities(const FunctionType& SystemFunction)
	{
		// Lock-free: iterates the pointer-stable Deleted mask, which already encodes the
		// (LastTickIndex, InterpolatedTick] window (filled during interpolation). See the StreamEntities concurrency model.
		for (auto It = GetEntityTag(EEntityTagType::Deleted).IterateSetBits(); It; ++It)
		{
			const int32 EntityIndex = It.GetIndex();
			SystemFunction(StateStream.ProducerProxy.GetStreamEntities().EntityState[EntityIndex], EntityIndex);
		}
	}

	template<typename EntityType>
	template<typename TagType, typename FunctionType>
	void TConsumerProxy<EntityType>::QueryTaggedEntities(const FunctionType& SystemFunction)
	{
		// Lock-free: iterates the pointer-stable tag bits, which already encode the
		// (LastTickIndex, InterpolatedTick] window (unioned during interpolation). Absent id = never triggered.
		const int32 TagId = Private::GetTagTypeId<EntityType, TagType>();
		if (const FChunkedBitArray* Tag = EntityAccessor.GetEntityTagPtr(TagId))
		{
			for (auto It = Tag->IterateSetBits(); It; ++It)
			{
				const int32 EntityIndex = It.GetIndex();
				SystemFunction(StateStream.ProducerProxy.GetStreamEntities().EntityState[EntityIndex], EntityIndex);
			}
		}
	}

	template<typename EntityType>
	template<typename TagType>
	bool TConsumerProxy<EntityType>::HasTaggedEntity(const int32 EntityIndex) const
	{
		return EntityAccessor.HasEntityTag(Private::GetTagTypeId<EntityType, TagType>(), EntityIndex);
	}

	template<typename EntityType>
	const FChunkedBitArray* TConsumerProxy<EntityType>::GetEntityTagPtr(const int32 TagId) const
	{
		return EntityAccessor.GetEntityTagPtr(TagId);
	}

	template<typename EntityType>
	bool TConsumerProxy<EntityType>::HasDirtyEntity(const int32 EntityIndex) const
	{
		const FChunkedBitArray& DirtyMask = GetEntityTag(EEntityTagType::Dirty);
		return DirtyMask.IsValidIndex(EntityIndex) && DirtyMask[EntityIndex];
	}

	template<typename EntityType>
	bool TConsumerProxy<EntityType>::HasCreatedEntity(const int32 EntityIndex) const
	{
		// The render accessor's Created tag is the union of the (LastTickIndex, InterpolatedTick] tick window,
		// filled once by InterpolateFrameData - so a creation fires exactly once, on the render frame that
		// first observes the tick containing it (an empty window fires nothing). Lock-free (pointer-stable).
		return EntityAccessor.HasEntityTag(EEntityTagType::Created, EntityIndex);
	}

	template<typename EntityType>
	bool TConsumerProxy<EntityType>::HasDeletedEntity(const int32 EntityIndex) const
	{
		// The render accessor's Deleted tag is the union of the (LastTickIndex, InterpolatedTick] tick window,
		// filled once by InterpolateFrameData - see HasCreatedEntity. Lock-free (pointer-stable).
		return EntityAccessor.HasEntityTag(EEntityTagType::Deleted, EntityIndex);
	}
	
	template<typename EntityType>
	void TConsumerProxy<EntityType>::ExecuteRegisteredSystems()
	{
		for (const TPublishOncePtr<TSystemInterface<EntityType>>& SystemFunction : StateStream.ProducerProxy.GetStreamSystems())
		{
			if (SystemFunction.IsValid() && SystemFunction->ConsumerTypeId == ConsumerTypeId)
			{
				SystemFunction->ExecuteSystemFunction(*this);
			}
		}
	}
	
	template<typename EntityType>
	void TConsumerProxy<EntityType>::InterpolateFrameData(StateStreamTime AbsoluteTime)
	{
		AdvanceFrameWindow(AbsoluteTime);

		const TArray<TPublishOncePtr<TComponentInterface<EntityType>>>& ProducerComponents = StateStream.ProducerProxy.GetProducerComponents();
		for (int32 ComponentId = 0; ComponentId < ProducerComponents.Num(); ++ComponentId)
		{
			InterpolateComponent(ComponentId);
		}
	}

	template<typename EntityType>
	template<typename ComponentType>
	void TConsumerProxy<EntityType>::InterpolateComponentData(StateStreamTime AbsoluteTime)
	{
		AdvanceFrameWindow(AbsoluteTime);
		InterpolateComponent(TComponentArray<EntityType, ComponentType>::TypeId);
	}

	template<typename EntityType>
	void TConsumerProxy<EntityType>::InterpolateComponent(const int32 ComponentId)
	{
		if (!InterpolatedTick || InterpolatedComponentIds.IsSet(ComponentId))
		{
			return;
		}

		// Both thread-side arrays are presized to MaxComponentTypes at construction (never grow), so
		// the render slot always exists and this stays realloc-free.
		const TArray<TPublishOncePtr<TComponentInterface<EntityType>>>& ProducerComponents = StateStream.ProducerProxy.GetProducerComponents();
		if (ProducerComponents[ComponentId])
		{
			InterpolatedComponentIds.SetBit(ComponentId);
			ProducerComponents[ComponentId]->InterpolateConsumerData(ConsumerEntities, EntityAccessor,
				InterpolatedTick, OldestTick.GetReference(), InterpolatedTime, LastTickIndex, ConsumerComponents[ComponentId]);
		}
	}

	template<typename EntityType>
	void TConsumerProxy<EntityType>::AdvanceFrameWindow(StateStreamTime AbsoluteTime)
	{
		if (bIsWindowAdvanced)
		{
			checkf(AbsoluteTime == WindowRequestedTime,
				TEXT("%s interpolated twice in one consumer frame at different times"), EntityType::DebugName);
			return;
		}
		bIsWindowAdvanced = true;
		WindowRequestedTime = AbsoluteTime;
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::AdvanceFrameWindow);

		// Lock-free: reads published (immutable) ticks no older than OldestTick, which the producer keeps, and
		// writes consumer-owned state. Serialized against GarbageCollectData by the FScene::Update frame order
		// (interpolate -> consumers -> GC), not a lock.

		// A fused producer keeps its newer writes in a tick it has not closed, so the frame can run past every
		// published tick: hold at the newest one until the producer closes again.
		if (PublishedTick && PublishedTick->TickTime < AbsoluteTime && PublishedTick->bFusedPast.load(std::memory_order_relaxed))
		{
			AbsoluteTime = PublishedTick->TickTime;
		}

		// No published tick yet (e.g. a stream claimed without a reservation, before its first close) means no
		// data to interpolate, so the frame skips the stream.
		if (PublishedTick && AbsoluteTime < TNumericLimits<StateStreamTime>::Max())
		{
			checkf(PublishedTick->TickTime >= AbsoluteTime,
				TEXT("Game tick not yet published to be used by interpolation"));
		}

		if(PublishedTick )
		{
			// Reset the render accessor's transient tags - the window union below repopulates the built-in
			// Created/Deleted AND every dynamic trigger tag; per-component interpolation + the
			// Created/Deleted fold repopulate Dirty. Done inside this block so a skipped interpolation
			// (no valid tick) retains the previous frame's set. The render thread is the only grower of
			// the render accessor's tags, and growth is bucket-stable, so the frame-ordered lock-free
			// readers are never invalidated.
			const int32 NumEntities = StateStream.ProducerProxy.GetStreamEntities().NumEntities();
			FEntityAccessor& ConsumerAccessor = EntityAccessor;
			for (uint32 TagId = 0, NumTags = ConsumerAccessor.EntityTags.Num(); TagId < NumTags; ++TagId)
			{
				FChunkedBitArray& Tag = ConsumerAccessor.EntityTags[TagId];
				Tag.PadToNum(NumEntities);
				Tag.ClearAllBits();
			}
			// Union ALL of a window tick's transient tags (built-in Created/Deleted + dynamic trigger
			// tags) into the render accessor. Id 0 (Dirty) is never set on tick accessors, so it unions
			// as a no-op; CombineWithBitwiseOR pads the destination bits itself.
			auto UnionTickTags = [&ConsumerAccessor](const FEntityAccessor& TickAccessor)
			{
				const int32 NumTickTags = TickAccessor.NumEntityTags();
				while (ConsumerAccessor.NumEntityTags() < NumTickTags)
				{
					ConsumerAccessor.EntityTags.AddDefaulted();
				}
				for (int32 TagId = 0; TagId < NumTickTags; ++TagId)
				{
					if (const FChunkedBitArray* TickTag = TickAccessor.GetEntityTagPtr(TagId))
					{
						ConsumerAccessor.EntityTags[static_cast<uint32>(TagId)].CombineWithBitwiseOR(*TickTag);
					}
				}
			};
			// Select the render tick = the keyframe we interpolate toward, via
			// LerpComponentData(FindLerpStartTick -> InterpolatedTick). Walk back from the newest published tick while
			// the previous tick is STRICTLY after AbsoluteTime: this yields the first time after AbsoluteTime (the
			// upcoming keyframe), clamped to the oldest tick when AbsoluteTime precedes it. Never past OldestTick: the
			// producer may be unlinking its PrevTick.
			TRefCountPtr<FProducerTick<EntityType>> LastTick = PublishedTick;
			{
				while (LastTick != OldestTick && LastTick->PrevTick && LastTick->PrevTick->TickTime > AbsoluteTime)
				{
					LastTick = LastTick->PrevTick;
				}

				// Several seals in one frame close several ticks at its time, and the walk back stops on the oldest of
				// them: the keyframe is the newest. NextTick is set before a tick is published, so it is safe up to
				// PublishedTick.
				while (LastTick != PublishedTick && LastTick->NextTick->TickTime == LastTick->TickTime)
				{
					LastTick = LastTick->NextTick;
				}
			}

			// The window only moves forward: walking it from InterpolatedTick to an older LastTick would run off
			// the published chain. A time before the consumed window holds at the previous frame's time.
			if (InterpolatedTick && !ensureMsgf(LastTick->TickIndex >= InterpolatedTick->TickIndex,
				TEXT("%s interpolation time %f went back before the consumed tick %u"),
				EntityType::DebugName, static_cast<double>(AbsoluteTime), InterpolatedTick->TickIndex))
			{
				LastTick = InterpolatedTick;
				AbsoluteTime = InterpolatedTime;
			}

			TRefCountPtr<FProducerTick<EntityType>> WindowTick = InterpolatedTick ?
					InterpolatedTick : OldestTick;
			EntityAccessor.CombineEntityTags(WindowTick->EntityAccessor, ETagCombineType::Equal);

			// The base's Dirty tags re-lerp what the last frame left part-way. After a part-way frame, GC kept the lerp
			// start as OldestTick, so the base's same-time predecessors are retained: what they wrote was left part-way
			// too. After landing exactly, OldestTick is the base and there is nothing to add.
			FProducerTick<EntityType>* FirstSameTimeTick = InterpolatedTick.GetReference();
			while (FirstSameTimeTick && FirstSameTimeTick != OldestTick && FirstSameTimeTick->PrevTick
				&& FirstSameTimeTick->PrevTick->TickTime == FirstSameTimeTick->TickTime)
			{
				FirstSameTimeTick = FirstSameTimeTick->PrevTick.GetReference();
				EntityAccessor.CombineComponentTags<EComponentTagType::Dirty>(FirstSameTimeTick->EntityAccessor);
			}

			// Entities deleted on the base or on those predecessors had their final visit last frame, but the Equal-base
			// copied the base's deletion-tick Dirty tags (and Valid ones for a same-tick creation, see
			// TProducerProxy::RemoveEntityData), and the predecessors' were just added back. Cleared only after every
			// predecessor is combined, since an older tick's Dirty tags can name an entity a newer one deleted. Their
			// indices stay in ConsumerEntities until GC retires the ticks, and cannot have been reused before that.
			for (FProducerTick<EntityType>* Tick = FirstSameTimeTick; Tick;
				Tick = (Tick == InterpolatedTick) ? nullptr : Tick->NextTick)
			{
				for (auto It = Tick->EntityAccessor.EntityTag(EEntityTagType::Deleted).IterateSetBits(); It; ++It)
				{
					EntityAccessor.ResetComponentsTags<EComponentTagType::Valid>(It.GetIndex(), false);
					EntityAccessor.ResetComponentsTags<EComponentTagType::Dirty>(It.GetIndex(), false);
				}
			}

			// Union the tag events of every tick in (LastTickIndex, InterpolatedTick]; LastTickIndex
			// is 0 on the first interpolation so the seed tick is included only then.
			LastTickIndex = InterpolatedTick ? InterpolatedTick->TickIndex : 0;
			if (WindowTick->TickIndex > LastTickIndex)
			{
				UnionTickTags(WindowTick->EntityAccessor);
			}
			while (WindowTick != LastTick)
			{
				check(WindowTick->NextTick);
				WindowTick = WindowTick->NextTick;
				EntityAccessor.CombineEntityTags(WindowTick->EntityAccessor, ETagCombineType::Or);
				UnionTickTags(WindowTick->EntityAccessor);
			}

			InterpolatedTick = WindowTick;
			ConsumerEntities.CombineWithBitwiseOR(EntityAccessor.EntityTag(EEntityTagType::Created));

			if (CanDebugStateStream() && CanDebugType<EntityType>())
			{
				UE_LOGF(LogStateStream, Log, "[RT][%ls][Tick=%d][Last=%d]-Interpolating state stream | Time=[%f->%f] | Published=%d",
					 EntityType::DebugName, InterpolatedTick->TickIndex, LastTickIndex,
						static_cast<double>(InterpolatedTime), static_cast<double>(AbsoluteTime), PublishedTick->TickIndex);
			}
			InterpolatedTime = AbsoluteTime;
		}

		{
			const uint32 ConsumedTickIndex = InterpolatedTick ? InterpolatedTick->TickIndex : 1;
			
			// Validation to check that deleted entities are in sync with ENQUEUE_RENDER_COMMAND
			for (int32& EntityIndex : DeleteCommands)
			{
				if (ConsumerEntities.IsSet(EntityIndex))
				{
					if (CanDebugStateStream() && (CanDebugEntity<EntityType>(EntityIndex) || !HasDeletedEntity(EntityIndex)))
					{
						UE_LOGF(LogStateStream, Log, "[RT][%ls][Entity=%d][Tick=%d][Last=%d][Stream=%p]-Deleted entity resource | Validation=%d",
							 EntityType::DebugName, EntityIndex, ConsumedTickIndex, LastTickIndex, &StateStream, HasDeletedEntity(EntityIndex));
					}
					check(HasDeletedEntity(EntityIndex));
				}
			}
			
			// Validation to check that created entities are in sync with ENQUEUE_RENDER_COMMAND
			for (int32& EntityIndex : CreateCommands)
			{
				if (ConsumerEntities.IsSet(EntityIndex))
				{
					if (CanDebugStateStream() && (CanDebugEntity<EntityType>(EntityIndex) || !HasCreatedEntity(EntityIndex)))
					{
						UE_LOGF(LogStateStream, Log, "[RT][%ls][Entity=%d][Tick=%d][Last=%d][Stream=%p]-Created entity resource | Validation=%d",
							 EntityType::DebugName, EntityIndex, ConsumedTickIndex, LastTickIndex, &StateStream, HasCreatedEntity(EntityIndex));
					}
					check(HasCreatedEntity(EntityIndex));
				}
			}
		}
		
		DeleteCommands.Reset();
		CreateCommands.Reset();

		// Created/Deleted were filled by the tick-window union above. Fold them into Dirty so newly
		// created/deleted entities appear in ForeachDirtyEntities even with no interpolatable component
		// data (one-shot events); per-component interpolation adds the interpolated entities.
		FChunkedBitArray& DirtyTag = EntityAccessor.EntityTag(EEntityTagType::Dirty);
		DirtyTag.CombineWithBitwiseOR(EntityAccessor.EntityTag(EEntityTagType::Created));
		DirtyTag.CombineWithBitwiseOR(EntityAccessor.EntityTag(EEntityTagType::Deleted));
	}
	
	template<typename EntityType>
	void TConsumerProxy<EntityType>::GarbageCollectData()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::GarbageCollectData);
		// Only drops the consumer's own view of the retired ticks: the ticks, entities and producer component
		// data are freed by the producer (ReclaimRetiredTicks) once OldestRetainedTickIndex passes them.
		// Runs inline AFTER every consumer in FScene::Update has observed the window (interpolate -> consumers
		// -> GC); do NOT dispatch it as an async task without restoring reader synchronization.
		bIsWindowAdvanced = false;
		InterpolatedComponentIds.ClearAllBits();

		if (OldestTick)
		{
			// Keep the lerp start only while the next frame may lerp from it: not after landing exactly on the
			// interpolated tick, and never past OldestTick, whose PrevTick the producer unlinks.
			TRefCountPtr<FProducerTick<EntityType>> LastTick = InterpolatedTick;
			if (InterpolatedTick && InterpolatedTick->TickTime != InterpolatedTime)
			{
				if (FProducerTick<EntityType>* LerpStartTick = FindLerpStartTick(InterpolatedTick.GetReference(), OldestTick.GetReference()))
				{
					LastTick = LerpStartTick;
				}
			}
			if (LastTick)
			{
				TRefCountPtr<FProducerTick<EntityType>> RemovedTick = OldestTick;
				while (RemovedTick.IsValid() && RemovedTick != LastTick)
				{
					for (int32 ComponentId = 0; ComponentId < ConsumerComponents.Num(); ++ComponentId)
					{
						if (ConsumerComponents[ComponentId])
						{
							// Clean deleted render component data
							ConsumerComponents[ComponentId]->RemoveDeletedData(RemovedTick,
								EntityAccessor, false);
						}
					}
					for (auto It = RemovedTick->EntityAccessor.EntityTag(EEntityTagType::Deleted).IterateSetBits(); It; ++It)
					{
						const int32 EntityIndex = It.GetIndex();
						if (ConsumerEntities.IsSet(EntityIndex))
						{
							EntityAccessor.RemoveEntityData(EntityIndex);
							ConsumerEntities.ClearBit(EntityIndex);
						}
					}

					RemovedTick = RemovedTick->NextTick;
				}
				OldestTick = LastTick;
				OldestRetainedTickIndex.store(OldestTick->TickIndex, std::memory_order_release);
			}
		}
	}
	
	template<typename EntityType>
	template <typename ComponentType>
	const TComponentArray<EntityType,ComponentType>* TConsumerProxy<EntityType>::GetComponentArray() const
	{
		static const uint32 ComponentIndex = TComponentArray<EntityType,ComponentType>::TypeId;
		
		if (ConsumerComponents.IsValidIndex(ComponentIndex))
		{
			if (TComponentInterface<EntityType>* ComponentArray = ConsumerComponents[ComponentIndex].Get())
			{
				check(ComponentArray->ComponentByteSize == sizeof(ComponentType));
				return static_cast<TComponentArray<EntityType,ComponentType>*>(ComponentArray);
			}
		}
		return nullptr;
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	const ComponentType& TConsumerProxy<EntityType>::GetComponentData(const int32 EntityIndex) const
	{
		// Lock-free - safe by FRAME ORDERING: every production caller (ExtractComponentData via the light /
		// primitive scene extensions) runs inline in FScene::UpdateAllPrimitiveSceneInfos strictly AFTER
		// InterpolateStateStreamData, so it can never overlap CombineEntityTags' non-atomic bulk mask
		// rewrite (which only runs inside InterpolateFrameData). Do NOT call this from parallel tasks or
		// from anything that can execute during interpolation without reintroducing synchronization.
		// The returned reference points into ComponentState, a chunked store that never moves elements.
		if (ConsumerEntities.IsSet(EntityIndex) && EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(
				TComponentArray<EntityType, ComponentType>::TypeId, EntityIndex))
		{
			if (const TComponentArray<EntityType,ComponentType>* ComponentArray = GetComponentArray<ComponentType>())
			{
				return ComponentArray->GetComponentData(EntityIndex, EntityAccessor);
			}
		}
		static ComponentType EmptyComponent;
		return EmptyComponent;
	}
	
	template<typename EntityType>
	void TConsumerProxy<EntityType>::EnqueueDeleteCommand(const int32 EntityIndex)
	{
		// Lock-free: appends to the RT-only DeleteCommands list. Not validated here: the frame window only acts
		// on commands for entities it still holds (ConsumerEntities) and drops the rest.
		DeleteCommands.Add(EntityIndex);
	}

	template<typename EntityType>
	void TConsumerProxy<EntityType>::EnqueueCreateCommand(const int32 EntityIndex)
	{
		// Lock-free: appends to the RT-only CreateCommands list (see EnqueueDeleteCommand).
		CreateCommands.Add(EntityIndex);
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	bool TConsumerProxy<EntityType>::HasValidComponent(const int32 EntityIndex) const
	{
		if (ConsumerEntities.IsSet(EntityIndex) && EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(
				TComponentArray<EntityType, ComponentType>::TypeId, EntityIndex))
		{
			if (const TComponentArray<EntityType,ComponentType>* ComponentArray = GetComponentArray<ComponentType>())
			{
				return true;
			}
		}
		return false;
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	bool TConsumerProxy<EntityType>::HasDirtyComponent(const int32 EntityIndex) const
	{
		if (ConsumerEntities.IsSet(EntityIndex) && EntityAccessor.template HasComponentTag<EComponentTagType::Dirty>(
				TComponentArray<EntityType, ComponentType>::TypeId, EntityIndex))
		{
			if (const TComponentArray<EntityType,ComponentType>* ComponentArray = GetComponentArray<ComponentType>())
			{
				return true;
			}
		}
		return false;
	}
}
