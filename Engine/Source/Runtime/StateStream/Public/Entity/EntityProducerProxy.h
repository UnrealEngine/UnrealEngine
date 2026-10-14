// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header
// directly. TProducerProxy: the game-thread entry points (ticks, entities, component writes).

#include "Entity/EntityComponentUtils.h"
#include "Entity/EntityComponentAccessor.h"
#include "Entity/EntityStreamHandle.h"
#include "Entity/EntityDataArray.h"
#include "Entity/ComponentDataArray.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Set.h"
#include "Containers/Array.h"
#include "Containers/PublishOncePtr.h"
#include "Containers/UnrealString.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "StateStreamDebugRenderer.h"
#include <type_traits>

namespace UE::StateStream::Private
{
	/** Producer side of an entity stream: records entity and component writes into the open tick. */
	template<typename EntityType>
	struct TProducerProxy final : public IProducerProxy
	{
		explicit TProducerProxy(TEntityStateStream<EntityType>& InputStream) : StateStream(InputStream)
		{
			ProducerComponents.SetNumZeroed(TEntityStateStream<EntityType>::MaxComponentTypes);
			StreamSystems.SetNumZeroed(TEntityStateStream<EntityType>::MaxComponentTypes);
		}

		/** Releases the tick chain one tick at a time: letting PrevTick cascade would recurse once per retained tick */
		~TProducerProxy()
		{
			CurrentTick = nullptr;
			OldestProducerTick = nullptr;
			TickPool.Empty();
			TRefCountPtr<FProducerTick<EntityType>> Tick = MoveTemp(NewestTick);
			while (Tick && Tick->GetRefCount() == 1)
			{
				TRefCountPtr<FProducerTick<EntityType>> PrevTick = MoveTemp(Tick->PrevTick);
				Tick = MoveTemp(PrevTick);
			}
		}

		/** Owned by the stream and handed out by reference: a copy would split the producer state */
		TProducerProxy(const TProducerProxy&) = delete;
		TProducerProxy& operator=(const TProducerProxy&) = delete;

		/** Asserts the caller may write this stream. The lane's thread validator decides when its producer type
		 *  declares one (see GetProducerTypeId), otherwise only the thread that opened the current tick may. */
		void CheckProducerThread() const
		{
#if DO_CHECK
			if (const FThreadValidator Validator = StateStream.ProducerThreadValidator)
			{
				checkf(Validator(), TEXT("%s written from thread %u, which its lane does not allow to produce."),
					EntityType::DebugName, FPlatformTLS::GetCurrentThreadId());
			}
			else
			{
				const uint32 OwningThreadId = ProducerThreadId.load(std::memory_order_relaxed);
				checkf(OwningThreadId == 0 || OwningThreadId == FPlatformTLS::GetCurrentThreadId(),
					TEXT("%s written from thread %u, not the thread its lane's producer opened the tick on (%u)."),
					EntityType::DebugName, FPlatformTLS::GetCurrentThreadId(), OwningThreadId);
			}
#endif
		}

		/** Asserts a tick is open: every write records into the current tick */
		void CheckInTick() const
		{
			checkf(IsInTick(), TEXT("%s written outside a producer tick: writes are only legal between BeginProducerTick and EndProducerTick."),
				EntityType::DebugName);
		}

		/** Add entity data to the state stream and return a handle. SourceTypeId picks the immutable id
		 *  partition (0 = none), read back via TConsumerProxy::GetSourceType / Filter::Source. */
		TStateStreamHandle<EntityType> AddEntityData(EntityType&& EntityData, const int32 SourceTypeId = 0);

		/** Sugar: add entity data sourced from a source type (any empty struct; see GetSourceTypeId) */
		template<typename SourceType>
		TStateStreamHandle<EntityType> AddEntityData(EntityType&& EntityData)
		{
			return AddEntityData(MoveTemp(EntityData), GetSourceTypeId<SourceType>());
		}
		
		/** Remove entity data from the state stream given a persistent id */
		void RemoveEntityData(const TStateStreamHandle<EntityType>& EntityHandle);

		/** Remove entity data given its index: the leak-backstop path (OnRemoveHandle), where the
		 *  handle object is mid-destruction and only its id survives */
		void RemoveEntityData(const uint32 EntityIndex);

		/** Trigger a one-shot tag (any empty struct) on the entity for the current tick. The consumer sees it
		 *  exactly once, via QueryTaggedEntities / ForeachTaggedEntities / Filter::Tagged. */
		template<typename TagType>
		void TriggerTagData(const TStateStreamHandle<EntityType>& EntityHandle);

		/** Get the number of stored entities */
		int32 NumStoredEntities() const;
		
		/** Get the number of stored components */
		template<typename ComponentType>
		int32 NumStoredComponents() const;
		
		/** Get the number of component types */
		int32 NumComponentTypes() const;
		
		/** Start building the current tick, on whichever thread the lane's producer runs */
		virtual void OpenCurrentTick() override;

		/** End building the current tick and return it, now the newest one, for publication */
		virtual TRefCountPtr<FStateStreamTick> CloseCurrentTick(StateStreamTime AbsoluteTime) override;

		/** Free every tick below the oldest one a consumer proxy retains, with its dropped component data and
		 *  deleted entities, and pool it for reuse */
		virtual void ReclaimRetiredTicks() override;

		virtual bool IsAtTickCap() const override
		{
			return NumRetainedTicks.load(std::memory_order_relaxed) >= TEntityStateStream<EntityType>::MaxRetainedTicks;
		}

		virtual void FuseCurrentTick() override;

		/** Draws the stream's stat statestream rows from the snapshot the producer built at its last tick close, and
		 *  asks for the next one. Any thread: it never touches the tick chain. */
		virtual void RenderDebugData(IStateStreamDebugRenderer& Renderer) override;

		/** Best-effort release of the leaked entity so it does not ghost. Only legal while a tick is open:
		  * the only closed-tick window is teardown, where the stream dies anyway */
		virtual void OnRemoveHandle(uint32 HandleId) override
		{
			if (bIsTickOpen.load(std::memory_order_acquire))
			{
				CheckProducerThread();
				RemoveEntityData(HandleId - 1);
			}
		}

		/** True between OpenCurrentTick and CloseCurrentTick: entity add/remove and component writes record
		 *  into the current tick, so they are only legal while one is open */
		bool IsInTick() const { return CurrentTick.IsValid(); }

		/** Get a producer-owned tick: the open one (Current) or the newest closed one (Newest) */
		template<EComponentTickType TickType>
		const TRefCountPtr<FProducerTick<EntityType>>& GetProducerTick() const
		{
			static_assert(TickType == EComponentTickType::Current || TickType == EComponentTickType::Newest,
				"The producer owns the Current and Newest ticks, the consumer proxy the others");
			if constexpr (TickType == EComponentTickType::Current)
			{
				return CurrentTick;
			}
			else
			{
				return NewestTick;
			}
		}

		/** Per-tick component history, indexed by component TypeId. The consumer reads it lock-free. */
		const TArray<TPublishOncePtr<TComponentInterface<EntityType>>>& GetProducerComponents() const { return ProducerComponents; }

		/** Entities of the stream. Only the producer adds and frees them; the consumer reads them lock-free. */
		const TEntityArray<EntityType>& GetStreamEntities() const { return StreamEntities; }

		/** Systems the consumers run after interpolation, each only on its own consumer type's proxy. Indexed by
		 *  payload component TypeId. */
		const TArray<TPublishOncePtr<TSystemInterface<EntityType>>>& GetStreamSystems() const { return StreamSystems; }

		/** Get the number of retained ticks (for debug only) */
		uint32 NumProducerTicks() const;

		/** Get the number of reclaimed ticks waiting for reuse (for debug only) */
		int32 NumPooledTicks() const { return TickPool.Num(); }

		/** Register the system the proxies of ConsumerTypeId run for a payload component. The first registration
		 *  per payload type wins, so every call site with the same PayloadName must pass an equivalent function. */
		template<typename ComponentType, typename FunctionType>
		void AddSystemFunction(uint32 ConsumerTypeId, FunctionType&& SystemFunction);
		
		/** Check if the entity component data has its mask valid */
		bool IsEntityValid(const TStateStreamHandle<EntityType>& EntityHandle) const;
		
		/** Check if the entity component data has its mask valid */
		template<typename ComponentType, EComponentTagType TagType>
		bool HasComponentTag(const TStateStreamHandle<EntityType>& EntityHandle, const FEntityAccessor& EntityAccessor) const;
		
		/** Set the component data */
		template<typename ComponentType>
		void SetComponentData(const TStateStreamHandle<EntityType>& EntityHandle, ComponentType&& ComponentData);
		
		/** Modify the entity data store in state stream */
		EntityType& ModifyEntityData(const TStateStreamHandle<EntityType>& EntityHandle);
		
		/** Modify the component data store in state stream */
		template<typename ComponentType>
		ComponentType& ModifyComponentData(const TStateStreamHandle<EntityType>& EntityHandle);

		/** Full-overwrite variant: skips the init-from-previous payload copy on a fresh per-tick slot.
		 *  CONTRACT: assign every member; a recycled slot arrives holding arbitrary parked data. */
		template<typename ComponentType>
		ComponentType& OverwriteComponentData(const TStateStreamHandle<EntityType>& EntityHandle);

		/** Read-only view of the component on the open tick, else on the newest closed one. Null when the
		 *  component is not valid there. */
		template<typename ComponentType>
		const ComponentType* ReadComponentData(const TStateStreamHandle<EntityType>& EntityHandle) const;

		/** Modify the components given a type */
		template <typename ComponentType>
		TComponentArray<EntityType,ComponentType>* ModifyComponentArray();
		
		/** Get the components given a type */
		template <typename ComponentType>
		const TComponentArray<EntityType,ComponentType>* GetComponentArray() const;
	private : 
		
		/** State stream the proxy is linked to */
		TEntityStateStream<EntityType>& StateStream;

		/** Per-tick component history, indexed by component TypeId: written and reclaimed here */
		TArray<TPublishOncePtr<TComponentInterface<EntityType>>> ProducerComponents;

		/** List of scene entities within that stream: added here, freed once their deletion tick retires */
		TEntityArray<EntityType> StreamEntities;

		/** System functions registered here and executed by the consumer, indexed by payload component TypeId */
		TArray<TPublishOncePtr<TSystemInterface<EntityType>>> StreamSystems;

		/** Tick being built between OpenCurrentTick and CloseCurrentTick, null otherwise */
		TRefCountPtr<FProducerTick<EntityType>> CurrentTick;

		/** Mirrors CurrentTick for OnRemoveHandle. A handle may only die off the producer thread at teardown, while no
		 *  tick is open, and this lets that case skip the release without reading CurrentTick. */
		std::atomic<bool> bIsTickOpen = false;

		/** Last closed tick, which the next one copies its topology forward from */
		TRefCountPtr<FProducerTick<EntityType>> NewestTick;

		/** Oldest tick not reclaimed yet, where ReclaimRetiredTicks resumes */
		TRefCountPtr<FProducerTick<EntityType>> OldestProducerTick;

		/** Reclaimed ticks reused by OpenCurrentTick, so steady-state ticks are allocation-free. Capped to
		 *  avoid hoarding after burst frames. */
		TArray<TRefCountPtr<FProducerTick<EntityType>>> TickPool;

		/** Max number of ticks stored in the pool */
		static constexpr int32 MaxPooledTicks = 8;

		/** Closed ticks not reclaimed yet. Atomic because the debug overlay reads it from any thread. */
		std::atomic<int32> NumRetainedTicks = 0;

		/** Tick counter used to increment tick indices */
		uint32 TickCounter = 1;

		/** What RenderDebugData draws, built on the producer thread, the only one allowed to walk the tick chain */
		struct FDebugSnapshot
		{
			struct FComponentRow
			{
				FString Name;
				int32 NumData = 0;
				int32 ComponentByteSize = 0;
				int64 MemorySize = 0;
				int32 NumValid = 0;

				/** Written since the last draw. While fusing, every write since the fuse began: the open tick's
				 *  dirty tags cannot be split per frame. */
				int32 NumDirty = 0;
			};

			/** Newest closed tick the snapshot was built at, 0 before the first one */
			uint32 TickIndex = 0;
			int32 NumLiveEntities = 0;
			int32 NumRemovedEntities = 0;
			int32 NumComponents = 0;
			int64 TotalMemory = 0;
			uint64 TopologyMemory = 0;
			int32 NumPooledTicks = 0;

			/** Filled only while the stream's details are expanded */
			TArray<FComponentRow> ComponentRows;
		};

		/** Rebuild DebugSnapshot if a draw asked for one since the last rebuild. Producer thread, at tick close or fuse. */
		void UpdateDebugSnapshot();

		FDebugSnapshot DebugSnapshot;
		UE::FMutex DebugSnapshotLock;

		/** Set by each draw, consumed by the next rebuild: one rebuild per draw, none once the overlay closes.
		 *  Set after LastDebugDrawnTickIndex, so the rebuild that consumes it reads that draw's index. */
		std::atomic<bool> bDebugSnapshotRequested = false;

		/** Whether the last draw had the details expanded, so the producer only builds the rows then */
		std::atomic<bool> bDebugRowsRequested = false;

		/** Newest tick the overlay already drew, so the next snapshot accumulates Dirty over the ticks after it */
		std::atomic<uint32> LastDebugDrawnTickIndex = 0;

		/** Serializes first-time system registration in AddSystemFunction */
		UE::FMutex SystemRegistrationLock;

		/** Serializes first-time component type registration in ModifyComponentArray */
		UE::FMutex ComponentRegistrationLock;

#if DO_CHECK
		/** Thread that opened the current tick, checked when the lane declares no thread validator */
		std::atomic<uint32> ProducerThreadId = 0;
#endif
	};
	
	template<typename EntityType>
	int32 TProducerProxy<EntityType>::NumComponentTypes() const
	{
		return ProducerComponents.Num();
	}

	template<typename EntityType>
	int32 TProducerProxy<EntityType>::NumStoredEntities() const
	{
		return StreamEntities.EntityState.GetUsedCount();
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	int32 TProducerProxy<EntityType>::NumStoredComponents() const
	{
		const TComponentArray<EntityType,ComponentType>* ComponentArray = GetComponentArray<ComponentType>();
		return ComponentArray ? ComponentArray->ComponentState.GetUsedCount() : 0;
	}
	
	template<typename EntityType>
	uint32 TProducerProxy<EntityType>::NumProducerTicks() const
	{
		return static_cast<uint32>(NumRetainedTicks.load(std::memory_order_relaxed));
	}

	template<typename EntityType>
	void TProducerProxy<EntityType>::UpdateDebugSnapshot()
	{
		// The plain load keeps the closed-overlay case free of a locked exchange on every tick close
		if (!bDebugSnapshotRequested.load(std::memory_order_relaxed) || !bDebugSnapshotRequested.exchange(false, std::memory_order_acquire))
		{
			return;
		}

		FDebugSnapshot Snapshot;

		// Counted rather than taken from ProducerComponents.Num(): that is the size of the array component type
		// ids index into, a fixed capacity identical for every stream, not the components this one defines.
		for (int32 ComponentId = 0; ComponentId < ProducerComponents.Num(); ++ComponentId)
		{
			if (ProducerComponents[ComponentId])
			{
				++Snapshot.NumComponents;
				Snapshot.TotalMemory += ProducerComponents[ComponentId]->GetMemorySize();
			}
		}

		// A removed entity keeps its slot and component data until the tick that deleted it retires, so leave those
		// out of the counts.
		TArray<const FEntityAccessor*, TInlineAllocator<8>> RetainedAccessors;
		if (CurrentTick)
		{
			RetainedAccessors.Add(&CurrentTick->EntityAccessor);
		}
		for (const FProducerTick<EntityType>* Tick = NewestTick.GetReference(); Tick; Tick = Tick->PrevTick.GetReference())
		{
			RetainedAccessors.Add(&Tick->EntityAccessor);
		}

		// Every retained and pooled tick keeps its own copy of the topology, on top of the component stores above
		for (const FEntityAccessor* RetainedAccessor : RetainedAccessors)
		{
			Snapshot.TopologyMemory += RetainedAccessor->GetTopologySize();
		}
		for (const TRefCountPtr<FProducerTick<EntityType>>& PooledTick : TickPool)
		{
			Snapshot.TopologyMemory += PooledTick->EntityAccessor.GetTopologySize();
		}
		Snapshot.NumPooledTicks = TickPool.Num();

		const FChunkedBitArray& ValidEntities = StreamEntities.EntityState.GetValidItems();
		FChunkedBitArray RemovedEntities;
		for (const FEntityAccessor* RetainedAccessor : RetainedAccessors)
		{
			RemovedEntities.CombineWithBitwiseOR(RetainedAccessor->EntityTag(EEntityTagType::Deleted));
		}
		FChunkedBitArray LiveEntities(ValidEntities);
		for (FChunkedBitArray::FSetBitIterator It = RemovedEntities.IterateSetBits(); It; ++It)
		{
			if (LiveEntities.IsSet(It.GetIndex()))
			{
				LiveEntities.ClearBit(It.GetIndex());
			}
		}
		Snapshot.NumLiveEntities = LiveEntities.NumSetBits();
		Snapshot.NumRemovedEntities = ValidEntities.NumSetBits() - Snapshot.NumLiveEntities;

		if (NewestTick)
		{
			Snapshot.TickIndex = NewestTick->TickIndex;
		}

		// While fusing, the open tick holds the writes since the newest close
		const FProducerTick<EntityType>* RowsTick = CurrentTick ? CurrentTick.GetReference() : NewestTick.GetReference();
		if (RowsTick && bDebugRowsRequested.load(std::memory_order_relaxed))
		{
			const FEntityAccessor& Accessor = RowsTick->EntityAccessor;

			// A tick closes on every scene update, so a frame's writes spread over several ticks
			const uint32 DrawnTickIndex = LastDebugDrawnTickIndex.load(std::memory_order_relaxed);
			TArray<const FEntityAccessor*, TInlineAllocator<8>> DirtyAccessors;
			if (CurrentTick)
			{
				DirtyAccessors.Add(&CurrentTick->EntityAccessor);
			}
			for (const FProducerTick<EntityType>* Tick = NewestTick.GetReference(); Tick && Tick->TickIndex > DrawnTickIndex;
				Tick = Tick->PrevTick.GetReference())
			{
				DirtyAccessors.Add(&Tick->EntityAccessor);
			}
			if (DirtyAccessors.IsEmpty())
			{
				DirtyAccessors.Add(&Accessor);
			}

			for (int32 ComponentId = 0; ComponentId < ProducerComponents.Num(); ++ComponentId)
			{
				const TComponentInterface<EntityType>* Component = ProducerComponents[ComponentId].Get();
				if (!Component)
				{
					continue;
				}

				typename FDebugSnapshot::FComponentRow& Row = Snapshot.ComponentRows.AddDefaulted_GetRef();
				Row.Name = Component->GetDebugName();
				Row.ComponentByteSize = Component->ComponentByteSize;
				Row.MemorySize = Component->GetMemorySize();

				if (Accessor.IsComponentValid(ComponentId))
				{
					Row.NumValid = LiveEntities.NumSetBitsInAnd(
						Accessor.ComponentTags[static_cast<uint8>(EComponentTagType::Valid)][ComponentId]);
				}

				FChunkedBitArray DirtyEntities;
				for (const FEntityAccessor* DirtyAccessor : DirtyAccessors)
				{
					if (DirtyAccessor->IsComponentValid(ComponentId))
					{
						DirtyEntities.CombineWithBitwiseOR(
							DirtyAccessor->ComponentTags[static_cast<uint8>(EComponentTagType::Dirty)][ComponentId]);
					}
				}
				Row.NumDirty = LiveEntities.NumSetBitsInAnd(DirtyEntities);

				TSet<int32> RemovedSlots;
				for (FChunkedBitArray::FSetBitIterator It = RemovedEntities.IterateSetBits(); It; ++It)
				{
					for (const FEntityAccessor* RetainedAccessor : RetainedAccessors)
					{
						const int32 ComponentOffset = RetainedAccessor->GetComponentOffset(ComponentId, It.GetIndex());
						if (ComponentOffset != INDEX_NONE)
						{
							RemovedSlots.Add(ComponentOffset);
						}
					}
				}
				Row.NumData = Component->GetNumData() - RemovedSlots.Num();
			}
		}

		UE::TUniqueLock Lock(DebugSnapshotLock);
		DebugSnapshot = MoveTemp(Snapshot);
	}

	template<typename EntityType>
	void TProducerProxy<EntityType>::RenderDebugData(IStateStreamDebugRenderer& Renderer)
	{
		const bool bExpanded = IsStreamExpanded(EntityType::DebugName);
		bDebugRowsRequested.store(bExpanded, std::memory_order_relaxed);

		FDebugSnapshot Snapshot;
		{
			UE::TUniqueLock Lock(DebugSnapshotLock);
			Snapshot = DebugSnapshot;
		}
		LastDebugDrawnTickIndex.store(Snapshot.TickIndex, std::memory_order_relaxed);
		bDebugSnapshotRequested.store(true, std::memory_order_release);

		// Ticks comes from the live counter, the rest from the snapshot, at most one producer tick old
		TStringBuilder<256> EntityLine;
		EntityLine.Appendf(TEXT("%s [%s]  Entities: %d (+%d removed)  |  Components: %d  |  Ticks: %d (+%d pooled)  |  Memory = %lld  |  Topology = %.1f MB"),
			bExpanded ? TEXT("-") : TEXT("+"),
			EntityType::DebugName,
			Snapshot.NumLiveEntities,
			Snapshot.NumRemovedEntities,
			Snapshot.NumComponents,
			NumProducerTicks(), Snapshot.NumPooledTicks, Snapshot.TotalMemory,
			double(Snapshot.TopologyMemory) / (1024.0 * 1024.0));

		if (!bExpanded)
		{
			Renderer.DrawText(*EntityLine, FColor::Yellow);
			return;
		}

		// Column headers first, then entity info, then component rows
		const FStringView ColumnNames[] = {
			FStringView(TEXT("Component")), FStringView(TEXT("Count")), FStringView(TEXT("Size (B)")),
			FStringView(TEXT("Memory (B)")), FStringView(TEXT("Valid")), FStringView(TEXT("Dirty"))
		};
		Renderer.DrawHeader(ColumnNames, FColor(255, 51, 0));
		Renderer.DrawText(*EntityLine, FColor::Yellow);

		const int32 MaxItems = IStateStreamDebugRenderer::GetMaxItemsPerGroup();
		for (int32 RowIndex = 0; RowIndex < Snapshot.ComponentRows.Num(); ++RowIndex)
		{
			if (RowIndex >= MaxItems)
			{
				Renderer.DrawMoreItemsMessage(Snapshot.ComponentRows.Num() - MaxItems);
				break;
			}

			const typename FDebugSnapshot::FComponentRow& Row = Snapshot.ComponentRows[RowIndex];
			const FString RowValues[] = {
				Row.Name,
				FString::Printf(TEXT("%d"), Row.NumData),
				FString::Printf(TEXT("%d"), Row.ComponentByteSize),
				FString::Printf(TEXT("%lld"), Row.MemorySize),
				FString::Printf(TEXT("%d"), Row.NumValid),
				FString::Printf(TEXT("%d"), Row.NumDirty)
			};
			const FStringView RowViews[] = { RowValues[0], RowValues[1], RowValues[2], RowValues[3], RowValues[4], RowValues[5] };
			Renderer.DrawRow(RowViews, FColor::Green, FColor::Green);
		}
	}
	
	template<typename EntityType>
	TStateStreamHandle<EntityType> TProducerProxy<EntityType>::AddEntityData(EntityType&& EntityData, const int32 SourceTypeId)
	{
		CheckInTick();

		int32 EntityIndex;
		{
			// No cross-thread lock needed: EntityState.Emplace synchronizes the store (partitioned chunk
			// binding, slot alloc, valid bit, free lists, count) via its own FreeListLock, so parallel producer
			// workers stay consistent on it. Only the producer frees entities (ReclaimRetiredTicks). The source
			// type is a property of the minted id (its chunk's partition), so there is no per-entity side array.
			EntityIndex = StreamEntities.EntityState.Emplace(SourceTypeId, MoveTemp(EntityData));
		}

		{
			// Conditional grow on the open tick accessor: the lock is taken only when the entity isn't
			// covered yet (new high-water or first touch after the tick's copy-forward reset the tags).
			// EnsureEntityCapacity sizes the transient tags LAST, so a passing probe means everything
			// SetEntityTag needs is grown, and the tag write below is a lock-free atomic bit set.
			FEntityAccessor& Accessor = CurrentTick->EntityAccessor;
			if (!Accessor.HasEntityCapacity(EntityIndex))
			{
				UE::TUniqueLock AccessorLock(Accessor.StructuralLock);
				Accessor.EnsureEntityCapacity(EntityIndex);
			}
			// Tag the entity as created on the current tick (transient; consumed once by interpolation).
			Accessor.SetEntityTag(EEntityTagType::Created, EntityIndex);
		}

		if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
		{
			UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][Tick=%d][Stream=%p]-Adding entity data", 
				EntityType::DebugName, EntityIndex, CurrentTick->TickIndex, &StateStream);
		}
	
		return TStateStreamHandle<EntityType>(StateStream, EntityIndex);
	}
	
	template<typename EntityType>
	void TProducerProxy<EntityType>::RemoveEntityData(const TStateStreamHandle<EntityType>& EntityHandle)
	{
		if (IsEntityValid(EntityHandle))
		{
			RemoveEntityData(EntityHandle.GetEntityIndex());
		}
	}

	template<typename EntityType>
	void TProducerProxy<EntityType>::RemoveEntityData(const uint32 EntityIndex)
	{
		CheckInTick();

		if (StreamEntities.IsValidIndex(EntityIndex))
		{
			if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
			{
				UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][Tick=%d][Stream=%p]-Removing entity data",
					EntityType::DebugName, EntityIndex, CurrentTick->TickIndex, &StateStream);
			}
			{
				// Conditional grow (see AddEntityData), then lock-free atomic tag/mask writes on the open
				// tick accessor. Deletion no longer touches a shared parallel array (the Deleted tag lives
				// on the tick).
				FEntityAccessor& Accessor = CurrentTick->EntityAccessor;
				if (!Accessor.HasEntityCapacity(EntityIndex))
				{
					UE::TUniqueLock AccessorLock(Accessor.StructuralLock);
					Accessor.EnsureEntityCapacity(EntityIndex);
				}
				Accessor.SetEntityTag(EEntityTagType::Deleted, EntityIndex);
				Accessor.MarkAllValidComponentsDirty(EntityIndex);
				// Clear the component VALID tags on the deletion tick (AFTER the dirty-marking above,
				// which iterates them). The render accessor's Equal-base lags one render frame behind
				// the window: without this, a deleted entity stayed visible for one EXTRA frame after
				// its one-shot Deleted tag was consumed, an untagged "ghost" visit with stale
				// pick-last data. With the clear, the OR-combined window still delivers exactly one
				// final visit (valid via the pre-deletion base, Deleted tag set), and the next frame's
				// Equal-base hides the entity.
				// A same-tick creation has no pre-deletion base, so it keeps its tags for the consumer to read
				// its data once; the consumer hides it when this tick becomes its base.
				if (!Accessor.HasEntityTag(EEntityTagType::Created, EntityIndex))
				{
					Accessor.ResetComponentsTags<EComponentTagType::Valid>(EntityIndex, false);
				}
			}
		}
	}
	
	template<typename EntityType>
	template<typename TagType>
	void TProducerProxy<EntityType>::TriggerTagData(const TStateStreamHandle<EntityType>& EntityHandle)
	{
		CheckInTick();

		const uint32 EntityIndex = EntityHandle.GetEntityIndex();
		if (IsEntityValid(EntityHandle) && StreamEntities.IsValidIndex(EntityIndex))
		{
			const int32 TagId = Private::GetTagTypeId<EntityType, TagType>();
			// Conditional grow (same shape as component writes): only the first trigger per tick or a new
			// entity high-water takes the lock; the bit set itself is lock-free.
			FEntityAccessor& Accessor = CurrentTick->EntityAccessor;
			if (!Accessor.HasTagCapacity(TagId, EntityIndex))
			{
				UE::TUniqueLock AccessorLock(Accessor.StructuralLock);
				Accessor.EnsureTagCapacity(TagId, EntityIndex);
			}
			Accessor.SetEntityTag(TagId, EntityIndex);

			if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
			{
				UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][Tick=%d][Stream=%p]-Triggering tag %d",
					EntityType::DebugName, EntityIndex, CurrentTick->TickIndex, &StateStream, TagId);
			}
		}
	}

	template<typename EntityType>
	template<typename ComponentType, typename FunctionType>
	void TProducerProxy<EntityType>::AddSystemFunction(uint32 ConsumerTypeId, FunctionType&& SystemFunction)
	{
		static const uint32 ComponentIndex = TComponentArray<EntityType,ComponentType>::TypeId;
		checkf(ComponentIndex < TEntityStateStream<EntityType>::MaxComponentTypes,
			TEXT("Component TypeId exceeds MaxComponentTypes: raise the cap on TEntityStateStream"));

		// Same shape as ModifyComponentArray: StreamSystems is presized and never reallocates, so this
		// check is lock-free once the system exists.
		if (StreamSystems[ComponentIndex].IsValid())
		{
			return;
		}

		UE::TUniqueLock Lock(SystemRegistrationLock);
		TPublishOncePtr<TSystemInterface<EntityType>>& Slot = StreamSystems[ComponentIndex];
		if (!Slot.IsValid())
		{
			Slot.Publish(MakeUnique<TStateStreamSystem<EntityType,ComponentType,std::decay_t<FunctionType>>>(ConsumerTypeId, Forward<FunctionType>(SystemFunction)));
		}
	}
	
	template<typename EntityType>
	void TProducerProxy<EntityType>::OpenCurrentTick()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::OpenCurrentTick);
#if DO_CHECK
		// Recorded before anything else: this tick's writes are checked against it
		ProducerThreadId.store(FPlatformTLS::GetCurrentThreadId(), std::memory_order_relaxed);
#endif
		CheckProducerThread();

		check(!CurrentTick);

		ReclaimRetiredTicks();

		// Reuse a retired tick so the copy-forward below is allocation-free. Only with a previous tick,
		// whose copy-forward overwrites the pooled accessor's stale topology.
		if (NewestTick && TickPool.Num() > 0)
		{
			CurrentTick = TickPool.Pop(EAllowShrinking::No);
		}
		if (!CurrentTick)
		{
			CurrentTick = MakeRefCount<FProducerTick<EntityType>>();
		}
		CurrentTick->TickIndex = TickCounter++;
		CurrentTick->bFusedPast.store(false, std::memory_order_relaxed);
		bIsTickOpen.store(true, std::memory_order_release);

		if (CanDebugStateStream() && CanDebugType<EntityType>())
		{
			UE_LOGF(LogStateStream, Log, "[GT][%ls][Tick=%d]-Begin game tick", 
				EntityType::DebugName, CurrentTick->TickIndex);
		}
		if (NewestTick)
		{
			// Copy-forward the latest topology; it also clears the Dirty component tags and the transient
			// entity tags, so the tick begins with no events.
			CurrentTick->EntityAccessor.CopyForwardFrom(NewestTick->EntityAccessor);
			CSV_CUSTOM_STAT(StateStream, TopologyCopiedMB, double(CurrentTick->EntityAccessor.GetTopologySize()) / (1024.0 * 1024.0), ECsvCustomStatOp::Accumulate);

			// Drop the component data of entities deleted on the tick we copied from. Their Deleted tag is
			// transient (not carried onto this tick), and the copy-forward keeps the data dropped thereafter.
			for (auto It = NewestTick->EntityAccessor.EntityTag(EEntityTagType::Deleted).IterateSetBits(); It; ++It)
			{
				CurrentTick->EntityAccessor.RemoveEntityData(It.GetIndex());
			}
		}
	}
	
	template<typename EntityType>
	TRefCountPtr<FStateStreamTick> TProducerProxy<EntityType>::CloseCurrentTick(StateStreamTime AbsoluteTime)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::CloseCurrentTick);
		CheckProducerThread();
		check(CurrentTick);
		
		if (CanDebugStateStream() && CanDebugType<EntityType>())
		{
			UE_LOGF(LogStateStream, Log, "[GT][%ls][Tick=%d]-End game tick | Time=%f",
				EntityType::DebugName, CurrentTick->TickIndex, static_cast<double>(AbsoluteTime));
		}
		
		// The returned tick is published to the lane's consumer by FStateStreamManager::CloseLaneTick.

		CurrentTick->TickTime = AbsoluteTime;
		CurrentTick->PrevTick = NewestTick;
		if (NewestTick)
		{
			check(NewestTick->TickTime <= AbsoluteTime);
			NewestTick->NextTick = CurrentTick.GetReference();
		}

		// the current tick is being reset and the newest one available to rendering
		// is getting updated
		if (!OldestProducerTick)
		{
			OldestProducerTick = CurrentTick;
		}
		NewestTick = CurrentTick;
		bIsTickOpen.store(false, std::memory_order_release);
		CurrentTick = nullptr;
		++NumRetainedTicks;

		UpdateDebugSnapshot();

		return TRefCountPtr<FStateStreamTick>(NewestTick.GetReference());
	}

	template<typename EntityType>
	void TProducerProxy<EntityType>::ReclaimRetiredTicks()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::ReclaimRetiredTicks);
		CheckProducerThread();

		// Acquire pairs with the consumer's release in GarbageCollectData: everything it did with these ticks
		// happened before, and it never reads the PrevTick of the retained tick, the one link written here.
		// The newest closed tick always stays: a consumer joining later starts from it, and it is the one the
		// watermark reaches when only retired proxies remain.
		const uint32 RetainedTickIndex = StateStream.GetOldestRetainedTickIndex();
		while (OldestProducerTick && OldestProducerTick != NewestTick && OldestProducerTick->TickIndex < RetainedTickIndex)
		{
			TRefCountPtr<FProducerTick<EntityType>> RetiredTick = MoveTemp(OldestProducerTick);
			FProducerTick<EntityType>* NextTick = RetiredTick->NextTick;
			check(NextTick);

			// Before unlinking: CleanDirtyData compares the retired tick against its NextTick
			for (int32 ComponentId = 0; ComponentId < ProducerComponents.Num(); ++ComponentId)
			{
				if (ProducerComponents[ComponentId])
				{
					ProducerComponents[ComponentId]->CleanDirtyData(StreamEntities, RetiredTick);
				}
			}
			StreamEntities.RemoveDeletedEntities(RetiredTick->EntityAccessor, RetiredTick->TickIndex);

			RetiredTick->NextTick = nullptr;
			NextTick->PrevTick = nullptr;
			OldestProducerTick = NextTick;
			--NumRetainedTicks;

			// Pool it (keeps its accessor allocations) when we hold the sole reference
			if (RetiredTick->GetRefCount() == 1 && TickPool.Num() < MaxPooledTicks)
			{
				TickPool.Add(MoveTemp(RetiredTick));
			}
		}
	}

	template<typename EntityType>
	void TProducerProxy<EntityType>::FuseCurrentTick()
	{
		CheckProducerThread();
		check(CurrentTick);

		if (CanDebugStateStream() && CanDebugType<EntityType>())
		{
			UE_LOGF(LogStateStream, Log, "[GT][%ls][Tick=%d]-Fuse game tick | Retained=%d",
				EntityType::DebugName, CurrentTick->TickIndex, NumRetainedTicks.load(std::memory_order_relaxed));
		}

		if (NewestTick)
		{
			NewestTick->bFusedPast.store(true, std::memory_order_relaxed);
		}

		// A fused lane stops closing ticks, so refresh here too or the overlay would freeze while the lane stalls.
		// The rows then read the open tick, which holds the fused writes.
		UpdateDebugSnapshot();
	}

	template<typename EntityType>
	template <typename ComponentType>
	TComponentArray<EntityType,ComponentType>* TProducerProxy<EntityType>::ModifyComponentArray()
	{
		static const uint32 ComponentIndex = TComponentArray<EntityType,ComponentType>::TypeId;
		static_assert(sizeof(ComponentType) > 0);
		checkf(ComponentIndex < TEntityStateStream<EntityType>::MaxComponentTypes,
			TEXT("Component TypeId exceeds MaxComponentTypes: raise the cap on TEntityStateStream"));

		// Lock-free fast path (a read lock measurably taxed bulk publishes): ProducerComponents is presized
		// and never reallocates, and each slot goes from null to valid once, under the write lock below.
		if (TComponentInterface<EntityType>* ComponentArray = ProducerComponents[ComponentIndex].Get())
		{
			check(ComponentArray->ComponentByteSize == sizeof(ComponentType));
			return static_cast<TComponentArray<EntityType,ComponentType>*>(ComponentArray);
		}

		{
			// Slow path: first-time registration of this component type, serialized by the write lock
			// (re-check under the lock: another thread may have registered while we raced here).
			UE::TUniqueLock Lock(ComponentRegistrationLock);

			TPublishOncePtr<TComponentInterface<EntityType>>& Slot = ProducerComponents[ComponentIndex];
			if (!Slot.Get())
			{
				Slot.Publish(MakeUnique<TComponentArray<EntityType,ComponentType>>());
			}

			TComponentInterface<EntityType>* ComponentArray = Slot.Get();
			check(ComponentArray->ComponentByteSize == sizeof(ComponentType));
			return static_cast<TComponentArray<EntityType,ComponentType>*>(ComponentArray);
		}
	}
	
	template<typename EntityType>
	bool TProducerProxy<EntityType>::IsEntityValid(const TStateStreamHandle<EntityType>& EntityHandle) const
	{
		const int32 EntityIndex = EntityHandle.GetEntityIndex();
		return (EntityHandle.IsHandleValid() && StreamEntities.IsValidIndex(EntityIndex));
	}
		
	template<typename EntityType>
	template<typename ComponentType, EComponentTagType TagType>
	bool TProducerProxy<EntityType>::HasComponentTag(const TStateStreamHandle<EntityType>& EntityHandle, const FEntityAccessor& EntityAccessor) const
	{
		const int32 EntityIndex = EntityHandle.GetEntityIndex();
		if (IsEntityValid(EntityHandle))
		{
			return EntityAccessor.template HasComponentTag<TagType>(
				TComponentArray<EntityType, ComponentType>::TypeId, EntityIndex);
		}
		return false;
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	void TProducerProxy<EntityType>::SetComponentData(const TStateStreamHandle<EntityType>& EntityHandle, ComponentType&& ComponentData)
	{
		CheckInTick();

		if (IsEntityValid(EntityHandle))
		{
			if (TComponentArray<EntityType,ComponentType>* ComponentArray = ModifyComponentArray<ComponentType>())
			{
				ComponentArray->SetComponentData(EntityHandle.GetEntityIndex(),
					MoveTemp(ComponentData), CurrentTick->EntityAccessor);
			}
		}
	}

	template<typename EntityType>
	EntityType& TProducerProxy<EntityType>::ModifyEntityData(const TStateStreamHandle<EntityType>& EntityHandle)
	{
		CheckInTick();
		check(IsEntityValid(EntityHandle));
		// Entity data is not snapshotted per tick and consumers read it lock-free once published
		checkf(CurrentTick->EntityAccessor.HasEntityTag(EEntityTagType::Created, EntityHandle.GetEntityIndex()),
			TEXT("%s entity data is immutable once published - put per-tick data in a component"), EntityType::DebugName);
		return StreamEntities.EntityState[EntityHandle.GetEntityIndex()];
	}

	template<typename EntityType>
    template<typename ComponentType>
    ComponentType& TProducerProxy<EntityType>::ModifyComponentData(const TStateStreamHandle<EntityType>& EntityHandle)
    {
		CheckInTick();
    	TComponentArray<EntityType,ComponentType>* ComponentArray = ModifyComponentArray<ComponentType>();
		// Raw pointer on purpose: the current tick is owned by CurrentTick for the whole game tick, and a
		// TRefCountPtr copy here costs two interlocked ops per component write (the publish hot path).
		FProducerTick<EntityType>* Tick = CurrentTick.GetReference();
		check(ComponentArray);

		ComponentType& ComponentData = ComponentArray->ModifyComponentData(EntityHandle.GetEntityIndex(), Tick->EntityAccessor);
		
		if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityHandle.GetEntityIndex()))
		{
			static const uint32 ComponentIndex = TComponentArray<EntityType,ComponentType>::TypeId;

			// Fast path: component already registered, no lock needed
			if (ProducerComponents.IsValidIndex(ComponentIndex)
				&& ProducerComponents[ComponentIndex].Get() && CanDebugEntity<EntityType>(EntityHandle.GetEntityIndex()))
			{
				UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][%ls][Component=%d][Tick=%d]-Modifying game component",
					EntityType::DebugName, EntityHandle.GetEntityIndex(), ProducerComponents[ComponentIndex]->GetDebugName(),
					 Tick->EntityAccessor.GetComponentOffset(ComponentIndex, EntityHandle.GetEntityIndex()), Tick->TickIndex);
			}
		}

		return ComponentData;
    }

	template<typename EntityType>
    template<typename ComponentType>
    ComponentType& TProducerProxy<EntityType>::OverwriteComponentData(const TStateStreamHandle<EntityType>& EntityHandle)
    {
		CheckInTick();
    	TComponentArray<EntityType,ComponentType>* ComponentArray = ModifyComponentArray<ComponentType>();
		// Raw pointer on purpose: see ModifyComponentData.
		FProducerTick<EntityType>* Tick = CurrentTick.GetReference();
		check(ComponentArray);

		return ComponentArray->OverwriteComponentData(EntityHandle.GetEntityIndex(), Tick->EntityAccessor);
    }

	template<typename EntityType>
	template<typename ComponentType>
	const ComponentType* TProducerProxy<EntityType>::ReadComponentData(const TStateStreamHandle<EntityType>& EntityHandle) const
	{
		// The newest closed tick is safe to read here: the consumer only retires ticks older than it.
		const FProducerTick<EntityType>* Tick = CurrentTick.GetReference();
		if (!Tick)
		{
			Tick = NewestTick.GetReference();
		}

		const TComponentArray<EntityType,ComponentType>* ComponentArray = GetComponentArray<ComponentType>();
		if (Tick && ComponentArray && HasComponentTag<ComponentType, EComponentTagType::Valid>(EntityHandle, Tick->EntityAccessor))
		{
			return &ComponentArray->GetComponentData(EntityHandle.GetEntityIndex(), Tick->EntityAccessor);
		}
		return nullptr;
	}
	
	template<typename EntityType>
	template <typename ComponentType>
	const TComponentArray<EntityType,ComponentType>* TProducerProxy<EntityType>::GetComponentArray() const
	{
		static const uint32 ComponentIndex = TComponentArray<EntityType,ComponentType>::TypeId;

		if (ProducerComponents.IsValidIndex(ComponentIndex))
		{
			if (TComponentInterface<EntityType>* ComponentArray = ProducerComponents[ComponentIndex].Get())
			{
				check(ComponentArray->ComponentByteSize == sizeof(ComponentType));
				return static_cast<TComponentArray<EntityType,ComponentType>*>(ComponentArray);
			}
		}
		return nullptr;
	}
}
