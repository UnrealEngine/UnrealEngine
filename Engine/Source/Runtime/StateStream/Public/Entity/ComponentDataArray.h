// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.

#include "StateStreamMath.h"
#include "Containers/StableSparseArray.h"
#include "Entity/EntityComponentAccessor.h"
#include "Entity/EntityComponentUtils.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Async/UniqueLock.h"
#include "Misc/App.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Containers/Array.h"
#include "Containers/PublishOncePtr.h"
#include "Entity/EntityDataArray.h"
#include "StateStreamDefinitions.h"
#include "StateStreamManager.h"

namespace UE::StateStream::Private
{
	/** Extract the struct/class name from a __FUNCSIG__ / __PRETTY_FUNCTION__ string.
	 *  Input:  "... GetTypeName<struct UE::StateStream::Light::FUpdateLightTransformComponent>(void)"
	 *  Output: "FUpdateLightTransformComponent" */
	inline FString ExtractComponentTypeName(const char* FuncSig)
	{
		FString Full(FuncSig);
		// Find the last '::' or last space before '>' to get the short name
		int32 EndIndex = INDEX_NONE;
		Full.FindLastChar(TEXT('>'), EndIndex);
		if (EndIndex == INDEX_NONE)
		{
			EndIndex = Full.Len();
		}
		// Search backwards from EndIndex for '::' or ' ' (struct/class keyword)
		int32 StartIndex = EndIndex - 1;
		while (StartIndex > 0)
		{
			if (Full[StartIndex] == TEXT(':') && Full[StartIndex - 1] == TEXT(':'))
			{
				StartIndex++;
				break;
			}
			if (Full[StartIndex] == TEXT(' '))
			{
				StartIndex++;
				break;
			}
			StartIndex--;
		}
		return Full.Mid(StartIndex, EndIndex - StartIndex);
	}

	/** Component array interface that will be used to call virtual functions from the state stream without knowing concrete type */
	template<typename EntityType>
	struct TComponentInterface
	{
		/** Main constructor for which the component item byte size is provided */
		explicit TComponentInterface(int32 InComponentByteSize) : ComponentByteSize(InComponentByteSize) {}
		virtual ~TComponentInterface() = default;

		/** Interpolate render data into the consumer's accessor, for the entities in the consumer's own entity set.
		 *  OldestTick is the consumer's oldest retained tick: its PrevTick is never read, the producer unlinks it. */
		virtual void InterpolateConsumerData(const FChunkedBitArray& ConsumerEntities, FEntityAccessor& ConsumerAccessor, const TRefCountPtr<FProducerTick<EntityType>> InterpolatedTick,
				const FProducerTick<EntityType>* OldestTick, const StateStreamTime& InterpolatedTime, const uint32 LastTickIndex,
				TPublishOncePtr<TComponentInterface<EntityType>>& ConsumerComponents) = 0;

		/** Clean all the deleted data */
		virtual void RemoveDeletedData(const TRefCountPtr<FProducerTick<EntityType>>& RemovedTick, FEntityAccessor& EntityAccessor, const bool bIsProducerArray) = 0;

		/** Clean all the modified data */
		virtual void CleanDirtyData(const TEntityArray<EntityType>& EntityArray, const TRefCountPtr<FProducerTick<EntityType>> ProducerTick) = 0;

		/** Get a human-readable debug name for this component type */
		virtual const TCHAR* GetDebugName() const
		{
			return TEXT("Unknown");
		}
		
		/** Heap footprint of this component's storage in bytes (allocated slots x byte size,
		 *  not live usage). Reflects the sparse store's high-water mark - slots are returned
		 *  to the free list on removal but the underlying buffer typically does not shrink. */
		virtual int64 GetMemorySize() const
		{
			return 0;
		}

		/** Number of live component instances currently stored (excludes freed slots). */
		virtual int32 GetNumData() const
		{
			return 0;
		}

		/** Number of bytes for each component item*/
		int32 ComponentByteSize = 0;
	};
	
	/** Typed component array */
	template <typename EntityType, typename ComponentType>
	struct TComponentArray : public TComponentInterface<EntityType>
	{
		using Super = TComponentInterface<EntityType>;

		/** Unique ID for the type of update, can be made to support registration like the SceneExtensions to rather than be compile time */
		static inline const uint32 TypeId = GetComponentTypeId<EntityType,ComponentType>();

		/** Default constructor */
		TComponentArray() : Super(sizeof(ComponentType)) {}

		//~ Begin TComponentInterface interface
		virtual void RemoveDeletedData(const TRefCountPtr<FProducerTick<EntityType>>& RemovedTick, FEntityAccessor& EntityAccessor, const bool bIsProducerArray) override;
		virtual void CleanDirtyData(const TEntityArray<EntityType>& EntityArray, const TRefCountPtr<FProducerTick<EntityType>> ProducerTick) override;
		virtual void InterpolateConsumerData(const FChunkedBitArray& ConsumerEntities, FEntityAccessor& ConsumerAccessor, const TRefCountPtr<FProducerTick<EntityType>> InterpolatedTick,
				const FProducerTick<EntityType>* OldestTick, const StateStreamTime& InterpolatedTime, const uint32 LastTickIndex,
				TPublishOncePtr<TComponentInterface<EntityType>>& ConsumerComponents) override;
		virtual const TCHAR* GetDebugName() const override;
		virtual int64 GetMemorySize() const override;
		virtual int32 GetNumData() const override;
		//~ End TComponentInterface interface
		
		/** Set the component data given an entity index and a topology */
		void SetComponentData(const int32 EntityIndex, ComponentType&& ComponentData, FEntityAccessor& EntityAccessor);
		
		/** Get the component data given a tick and an entity index */
		const ComponentType& GetComponentData(const int32 EntityIndex, const FEntityAccessor& EntityAccessor) const;
		
		/** Modify a component data and return a reference to be filled */
		ComponentType& ModifyComponentData(const int32 EntityIndex, FEntityAccessor& EntityAccessor);

		/** Like ModifyComponentData but for FULL overwrites: a fresh per-tick slot is NOT initialized
		 *  from the previous value, skipping a whole payload copy - the zero-copy publish path for
		 *  pose-like components rewritten every tick. CONTRACT: the caller must assign every member;
		 *  a recycled slot arrives holding arbitrary parked data. */
		ComponentType& OverwriteComponentData(const int32 EntityIndex, FEntityAccessor& EntityAccessor);

		/** Remove component data given an entity index and a topology */
		bool RemoveComponentData(const int32 EntityIndex, const FEntityAccessor& EntityAccessor);
		
		/** Lerp the component data. Raw tick pointers: it runs per entity inside the parallel blend, where
		 *  refcounting the two shared ticks would contend on their cache lines. The caller keeps them alive. */
		void LerpComponentData(const int32 EntityIndex, const StateStreamTime& InterpolatedTime, const FProducerTick<EntityType>* PrevTick,
			const FProducerTick<EntityType>* NextTick, ComponentType& InterpData);

	private:
		/** Shared body of ModifyComponentData / OverwriteComponentData */
		template<bool bInitFromPrevious>
		ComponentType& ModifyComponentDataImpl(const int32 EntityIndex, FEntityAccessor& EntityAccessor);

	public:
		
		/** Component data / entity indices state. RECYCLE mode: freed slots (per-tick history copies
		 *  released by CleanDirtyData / RemoveDeletedData) keep their elements constructed, so the next
		 *  emplace assigns into the parked payload's heap capacity - steady-state ticking does zero
		 *  allocator traffic in the store, and publishes write into cache-warm buffers. */
		TStableSparseArray<TPair<ComponentType,int32>, true /*bRecycleElements*/> ComponentState;

		/** Reusable scratch for the per-frame dirty-set computation, owned by whichever side owns this array:
		 *  CleanDirtyData uses the producer array's, InterpolateConsumerData the consumer array's. */
		FChunkedBitArray ScratchDirtyBits;

		/** Reusable scratch holding the dirty entity indices gathered from ScratchDirtyBits, giving
		 *  InterpolateConsumerData a balanced index domain for its ParallelFor (consumer array only). */
		TArray<int32> ScratchDirtyIndices;

		/** ENDPOINT ALIASING: whenever interpolation resolves to taking ONE tick's value verbatim
		 *  (factor 0/1 endpoints, creation-frame snap, deletion pick-last), the render accessor's
		 *  offset points DIRECTLY at the game store's slot instead of copying the payload into a
		 *  render-store slot - zero copy and zero render-side storage for snap frames. Aliased offsets
		 *  are encoded strictly below INDEX_NONE so every render-side consumer can tell them apart. */
		static FORCEINLINE bool IsAliasedComponentOffset(const int32 ComponentOffset)
		{
			return ComponentOffset < INDEX_NONE;
		}
		static FORCEINLINE int32 EncodeAliasedComponentOffset(const int32 ProducerOffset)
		{
			return -ProducerOffset - 2;
		}
		static FORCEINLINE int32 DecodeAliasedComponentOffset(const int32 ComponentOffset)
		{
			return -ComponentOffset - 2;
		}

		/** Game-side counterpart used to decode aliased offsets. Set (each interpolation) on the
		 *  RENDER-side array only; stays null on game-side arrays, whose accessors never alias. */
		const TComponentArray<EntityType, ComponentType>* AliasSource = nullptr;
	};
	
	template <typename EntityType, typename ComponentType>
	const TCHAR* TComponentArray<EntityType, ComponentType>::GetDebugName() const
	{
		static FString CachedName = ExtractComponentTypeName(UE::StateStream::Private::GetTypeName<ComponentType>());
		return *CachedName;
	}
	
	template <typename EntityType, typename ComponentType>
	int64 TComponentArray<EntityType, ComponentType>::GetMemorySize() const
	{
		// High-water heap footprint: ComponentState.Num() includes freed slots that the
		// sparse store keeps around for reuse. This deliberately reports the actual
		// memory backing the store, not the live count.
		return int64(Super::ComponentByteSize) * ComponentState.Num();
	}

	template <typename EntityType, typename ComponentType>
	int32 TComponentArray<EntityType, ComponentType>::GetNumData() const
	{
		// Live count, not allocated slot count. Freed slots (from RemoveComponentData /
		// CleanDirtyData / RemoveDeletedData) are excluded so the stat overlay's Count
		// column reflects what's actually in use right now.
		return ComponentState.GetUsedCount();
	}
	
	template <typename EntityType, typename ComponentType>
	bool TComponentArray<EntityType, ComponentType>::RemoveComponentData(const int32 EntityIndex, const FEntityAccessor& EntityAccessor)
	{
		const int32 ComponentOffset = EntityAccessor.GetComponentOffset(TypeId,EntityIndex);
		if (IsAliasedComponentOffset(ComponentOffset))
		{
			// Alias into the game store - this (render) store holds nothing to free; the game side
			// frees its own slot when the owning tick retires. The accessor entry itself is cleared
			// by the entity-level RemoveEntityData that follows in GC.
			return false;
		}
		if (ComponentOffset != INDEX_NONE && ComponentState.IsValidIndex(ComponentOffset))
		{
			ComponentState.RemoveAt(ComponentOffset);
			return true;
		}
		return false;
	}
	
	template <typename EntityType, typename ComponentType>
	template <bool bInitFromPrevious>
	ComponentType& TComponentArray<EntityType, ComponentType>::ModifyComponentDataImpl(const int32 EntityIndex, FEntityAccessor& EntityAccessor)
	{
		// Conditional grow: the lock-free monotonic probe passes in steady state, so a component write
		// takes NO lock at all - parallel GT workers only serialize on the first touch of a new
		// (component, entity high-water) combination. Element work below is fully lock-free
		// (bucket-stable storage; ComponentState never moves elements, so the returned reference stays valid).
		if (!EntityAccessor.HasComponentCapacity(TypeId, EntityIndex))
		{
			UE::TUniqueLock Grow(EntityAccessor.StructuralLock);
			EntityAccessor.EnsureComponentCapacity(TypeId, EntityIndex);
		}
		int32 ComponentOffset = EntityAccessor.GetComponentOffset(TypeId, EntityIndex);
		if (IsAliasedComponentOffset(ComponentOffset))
		{
			// A render offset aliasing the game store (endpoint frames) is not a slot of THIS store -
			// treat as absent and claim a real one below. Game accessors never hold aliased offsets;
			// this is one compare on an already-loaded value.
			ComponentOffset = INDEX_NONE;
		}

		// New component slot for this entity (first write of this tick or first appearance): claim a
		// slot and initialize it IN PLACE from the previous value - the copy-assign lands in the
		// recycled slot's existing heap capacity (steady-state zero-allocation). The overwrite flavor
		// skips that copy entirely: the caller assigns every member over the parked data.
		if (ComponentOffset == INDEX_NONE || !EntityAccessor.template HasComponentTag<EComponentTagType::Dirty>(TypeId, EntityIndex) ||
				!EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(TypeId, EntityIndex) || !ComponentState.IsValidIndex(ComponentOffset))
		{
			const int32 PrevOffset = (ComponentOffset != INDEX_NONE && ComponentState.IsValidIndex(ComponentOffset)) ? ComponentOffset : INDEX_NONE;
			ComponentOffset = ComponentState.EmplaceAndInit([this, PrevOffset, EntityIndex](TPair<ComponentType, int32>& Slot)
			{
				if constexpr (bInitFromPrevious)
				{
					if (PrevOffset != INDEX_NONE)
					{
						Slot.Key = ComponentState[PrevOffset].Key;
					}
					else
					{
						Slot.Key = ComponentType();
					}
				}
				Slot.Value = EntityIndex;
			});
			EntityAccessor.SetComponentOffset(TypeId, EntityIndex, ComponentOffset);
		}
		return ComponentState[ComponentOffset].Key;
	}

	template <typename EntityType, typename ComponentType>
	ComponentType& TComponentArray<EntityType, ComponentType>::ModifyComponentData(const int32 EntityIndex, FEntityAccessor& EntityAccessor)
	{
		return ModifyComponentDataImpl<true /*bInitFromPrevious*/>(EntityIndex, EntityAccessor);
	}

	template <typename EntityType, typename ComponentType>
	ComponentType& TComponentArray<EntityType, ComponentType>::OverwriteComponentData(const int32 EntityIndex, FEntityAccessor& EntityAccessor)
	{
		return ModifyComponentDataImpl<false /*bInitFromPrevious*/>(EntityIndex, EntityAccessor);
	}

	template <typename EntityType, typename ComponentType>
	void TComponentArray<EntityType, ComponentType>::SetComponentData(const int32 EntityIndex, ComponentType&& ComponentData, FEntityAccessor& EntityAccessor)
	{
		// Conditional grow, then lock-free element work (see ModifyComponentData).
		if (!EntityAccessor.HasComponentCapacity(TypeId, EntityIndex))
		{
			UE::TUniqueLock Grow(EntityAccessor.StructuralLock);
			EntityAccessor.EnsureComponentCapacity(TypeId, EntityIndex);
		}
		const int32 ComponentOffset = EntityAccessor.GetComponentOffset(TypeId, EntityIndex);

		// Update existing modified component
		if (ComponentOffset != INDEX_NONE && EntityAccessor.HasComponentTag<EComponentTagType::Dirty>(TypeId, EntityIndex) &&
				EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(TypeId, EntityIndex) && ComponentState.IsValidIndex(ComponentOffset))
		{
			check(ComponentState[ComponentOffset].Value == EntityIndex);
			ComponentState[ComponentOffset].Key = MoveTemp(ComponentData);
		}
		else // New component slot for this entity: move the caller's payload into the claimed slot
		{
			EntityAccessor.SetComponentOffset(TypeId, EntityIndex,
				ComponentState.EmplaceAndInit([&ComponentData, EntityIndex](TPair<ComponentType, int32>& Slot)
				{
					Slot.Key = MoveTemp(ComponentData);
					Slot.Value = EntityIndex;
				}));
		}
	}
	
	template <typename EntityType, typename ComponentType>
	const ComponentType& TComponentArray<EntityType, ComponentType>::GetComponentData(const int32 EntityIndex, const FEntityAccessor& EntityAccessor) const
	{
		const int32 ComponentOffset = EntityAccessor.GetComponentOffset(TypeId,EntityIndex);
		if (IsAliasedComponentOffset(ComponentOffset))
		{
			// Endpoint alias: read the game store's slot directly. Lifetime is guaranteed by frame
			// ordering (the aliased tick cannot retire before this frame's consumers ran), with the
			// recycling store's park-don't-free behavior as a second line of defense.
			checkSlow(AliasSource);
			return AliasSource->ComponentState[DecodeAliasedComponentOffset(ComponentOffset)].Key;
		}
		check(ComponentOffset != INDEX_NONE && ComponentState.IsValidIndex(ComponentOffset));
		return ComponentState[ComponentOffset].Key;
	}
	
	template <typename EntityType, typename ComponentType>
	void TComponentArray<EntityType, ComponentType>::LerpComponentData(const int32 EntityIndex, const StateStreamTime& InterpolatedTime,
		const FProducerTick<EntityType>* PrevTick, const FProducerTick<EntityType>* NextTick, ComponentType& InterpData)
	{
		const bool bValidPrev = PrevTick && PrevTick->EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(TypeId, EntityIndex);
		const bool bValidNext = NextTick && NextTick->EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(TypeId, EntityIndex);

		check(bValidPrev || bValidNext);

		// Next-first on time equality: with same-time ticks the NEWEST tick's data is the frame's
		// value (see the alias resolution in InterpolateConsumerData, which mirrors this order).
		if (bValidNext && (NextTick->TickTime == InterpolatedTime || !bValidPrev))
		{
			InterpData = GetComponentData(EntityIndex, NextTick->EntityAccessor);
		}
		else if (bValidPrev && (PrevTick->TickTime == InterpolatedTime || !bValidNext))
		{
			InterpData = GetComponentData(EntityIndex, PrevTick->EntityAccessor);
		}
		else if (bValidPrev && bValidNext)
		{
			const double DeltaTime = NextTick->TickTime - PrevTick->TickTime;

			FStateStreamInterpolateContext Context;
			Context.Factor = (DeltaTime == 0.0) ? 0.0 : (InterpolatedTime - PrevTick->TickTime) / DeltaTime;

			StateStreamInterpolate(Context, InterpData, GetComponentData(EntityIndex, PrevTick->EntityAccessor),
																  GetComponentData(EntityIndex, NextTick->EntityAccessor));
		}
	}
	
	template <typename EntityType, typename ComponentType>
	void TComponentArray<EntityType, ComponentType>::InterpolateConsumerData(const FChunkedBitArray& ConsumerEntities, FEntityAccessor& ConsumerAccessor,
		const TRefCountPtr<FProducerTick<EntityType>> InterpolatedTick, const FProducerTick<EntityType>* OldestTick,
		const StateStreamTime& InterpolatedTime, const uint32 LastTickIndex, TPublishOncePtr<TComponentInterface<EntityType>>& ConsumerComponents)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::InterpolateComponent);
		if (ConsumerAccessor.IsComponentValid(TypeId))
		{
			if (!ConsumerComponents.IsValid())
			{
				ConsumerComponents.Publish(MakeUnique<TComponentArray<EntityType,ComponentType>>());
			}
			TComponentArray<EntityType,ComponentType>* InterpolatedComponent =
				static_cast<TComponentArray<EntityType,ComponentType>*>(ConsumerComponents.Get());
			InterpolatedComponent->AliasSource = this; // enables endpoint-alias decoding on render reads
			
			// The consumer array's scratch: this producer array's is CleanDirtyData's, on the producer thread
			FChunkedBitArray& DirtyInstances = InterpolatedComponent->ScratchDirtyBits;
			DirtyInstances.CopyFrom(ConsumerEntities);
			DirtyInstances.CombineWithBitwiseAND(ConsumerAccessor.ComponentTags[
				static_cast<uint8>(EComponentTagType::Dirty)][TypeId]);
			DirtyInstances.CombineWithBitwiseAND(ConsumerAccessor.ComponentTags[
				static_cast<uint8>(EComponentTagType::Valid)][TypeId]);
			
			// Null once the consumer retains only the interpolated tick's time: it landed exactly on it, so no lerp is needed
			const TRefCountPtr<FProducerTick<EntityType>> PrevTick = FindLerpStartTick(InterpolatedTick.GetReference(), OldestTick);
			const int32 LowerTick = PrevTick ? PrevTick->TickIndex : InterpolatedTick->TickIndex;

			// Gather the dirty entity indices once (reused scratch) to give the blend below a balanced
			// ParallelFor domain when the set is large.
			TArray<int32>& DirtyIndices = InterpolatedComponent->ScratchDirtyIndices;
			DirtyIndices.Reset();
			for (auto It = DirtyInstances.IterateSetBits(); It; ++It)
			{
				DirtyIndices.Add(It.GetIndex());
			}
			if (DirtyIndices.IsEmpty())
			{
				return;
			}

			// Mark every visited entity render-dirty in ONE word-wise OR - the visited set IS
			// DirtyInstances. (Profiled: the per-entity atomic SetEntityTag this replaces was the
			// largest bookkeeping item left in the loop.) Non-atomic bulk op is safe here: this is the
			// same serial frame-ordered phase that already rebuilds the render accessor's tags.
			ConsumerAccessor.EntityTag(EEntityTagType::Dirty).CombineWithBitwiseOR(DirtyInstances);

			// Serial pre-grow to the dirty high-water (set-bit iteration is ascending, so Last() is the
			// max): every capacity probe inside the loop below then passes, so ModifyComponentData's
			// conditional growth branch is never entered concurrently by the ParallelFor tasks.
			if (!ConsumerAccessor.HasComponentCapacity(TypeId, DirtyIndices.Last()))
			{
				UE::TUniqueLock Grow(ConsumerAccessor.StructuralLock);
				ConsumerAccessor.EnsureComponentCapacity(TypeId, DirtyIndices.Last());
			}

			auto InterpolateEntity = [&](const int32 EntityIndex)
			{
				// (Entity Dirty tags were bulk-OR'd above - no per-entity tag write here.)

				// Resolve the entity's render source BEFORE claiming any render-store slot: every case
				// that takes ONE tick's value verbatim (exact-tick endpoints, creation-frame snap,
				// deletion pick-last) ALIASES the game slot - zero copy, zero render storage. Only a
				// genuine two-keyframe blend materializes into a render slot below. The branch order
				// mirrors LerpComponentData exactly.
				int32 AliasedProducerOffset = INDEX_NONE;

				// A null offset means the entity was deleted at or before LowerTick (OpenCurrentTick dropped
				// its data): pick the last available data in the history.
				if (InterpolatedTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex) != INDEX_NONE)
				{
					const bool bValidPrev = PrevTick && PrevTick->EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(TypeId, EntityIndex);
					const bool bValidNext = InterpolatedTick->EntityAccessor.template HasComponentTag<EComponentTagType::Valid>(TypeId, EntityIndex);
					// Next is checked first: when several ticks share one time both keyframes can equal
					// InterpolatedTime, and the newest one is the value the frame must show.
					if (bValidNext && (InterpolatedTick->TickTime == InterpolatedTime || !bValidPrev))
					{
						AliasedProducerOffset = InterpolatedTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex);
					}
					else if (bValidPrev && (PrevTick->TickTime == InterpolatedTime || !bValidNext))
					{
						AliasedProducerOffset = PrevTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex);
					}
					else if (!bValidNext && !bValidPrev)
					{
						// Deleted on the interpolated tick and not valid at the lerp start (created after it, or no
						// older time retained): removal clears Valid but keeps the offset, which still holds the last value.
						AliasedProducerOffset = InterpolatedTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex);
					}
					// else: both keyframes valid at distinct times -> real blend below
				}
				else
				{
					TRefCountPtr<FProducerTick<EntityType>> LastTick = InterpolatedTick;
					int32 LastOffset = LastTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex);

					// Never past OldestTick: the entity was valid in the previous frame's tick, which is at or after it
					while (LastOffset == INDEX_NONE && LastTick.IsValid() && LastTick.GetReference() != OldestTick)
					{
						LastTick = LastTick->PrevTick;
						// Re-check validity before dereferencing: the walk can reach the start of the
						// history (PrevTick == null), in which case we leave LastOffset == INDEX_NONE and
						// let the check() below report the broken invariant instead of crashing here.
						LastOffset = LastTick.IsValid() ? LastTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex) : INDEX_NONE;
					}
					check(LastOffset != INDEX_NONE && ComponentState.IsValidIndex(LastOffset));
					AliasedProducerOffset = LastOffset;

					if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
					{
						UE_LOGF(LogStateStream, Log, "[RT][%ls][Entity=%d][%ls][Component=%d][Tick=%d][Prev=%d]-Skipping component interpolation | Time=%f",
							EntityType::DebugName, EntityIndex,GetDebugName(), ConsumerAccessor.GetComponentOffset(TypeId, EntityIndex), InterpolatedTick->TickIndex, LowerTick, static_cast<double>(InterpolatedTime));
					}
				}

				if (AliasedProducerOffset != INDEX_NONE)
				{
					// Park any real render slot this entity held (recycled for future blend frames),
					// then point the render offset at the game slot. Lifetime: the producer only frees slots
					// of ticks below OldestRetainedTickIndex, which GC publishes after this frame's consumers ran.
					const int32 OldOffset = ConsumerAccessor.GetComponentOffset(TypeId, EntityIndex);
					if (OldOffset >= 0 && InterpolatedComponent->ComponentState.IsValidIndex(OldOffset))
					{
						InterpolatedComponent->ComponentState.RemoveAt(OldOffset);
					}
					ConsumerAccessor.SetComponentOffset(TypeId, EntityIndex, EncodeAliasedComponentOffset(AliasedProducerOffset));
					return;
				}

				// Overwrite, not Modify: LerpComponentData assigns the whole value, and initializing from the
				// previous value would reset a recycled slot and free the heap capacity it parks.
				ComponentType& InterpData = InterpolatedComponent->OverwriteComponentData(EntityIndex, ConsumerAccessor);
				LerpComponentData(EntityIndex, InterpolatedTime, PrevTick.GetReference(), InterpolatedTick.GetReference(), InterpData);

				if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
				{
					UE_LOGF(LogStateStream, Log, "[RT][%ls][Entity=%d][%ls][Component=%d][Tick=%d][Prev=%d]-Interpolating render component | Time=%f",
						EntityType::DebugName, EntityIndex, GetDebugName(), ConsumerAccessor.GetComponentOffset(TypeId, EntityIndex), InterpolatedTick->TickIndex, LowerTick, static_cast<double>(InterpolatedTime));
				}
			};

			// Large dirty sets blend in parallel. The per-entity work is parallel-safe by construction:
			// each iteration writes only its own entity's render slot (bucket-stable, never moved),
			// SetEntityTag is an atomic bit-set, and the tick accessors read are published/immutable.
			// Capacity growth was hoisted above (serial pre-grow to the dirty high-water), so
			// ModifyComponentData's growth branch never runs inside the loop; its slot Emplace still
			// takes the store's FreeListLock on the first render-side appearance of an entity's
			// component, which is contention (first frame), not a hazard. The ParallelFor joins before
			// returning, so downstream consumers keep the frame-ordering contract untouched.
			// Small sets stay serial: task dispatch would cost more than it buys.
			constexpr int32 MinEntitiesForParallel = 256;
			if (DirtyIndices.Num() >= MinEntitiesForParallel && FTaskGraphInterface::IsRunning() && FApp::ShouldUseThreadingForPerformance())
			{
				ParallelFor(DirtyIndices.Num(), [&DirtyIndices, &InterpolateEntity](const int32 Index)
				{
					InterpolateEntity(DirtyIndices[Index]);
				});
			}
			else
			{
				for (const int32 EntityIndex : DirtyIndices)
				{
					InterpolateEntity(EntityIndex);
				}
			}
		}
	}
	
	template <typename EntityType, typename ComponentType>
	void TComponentArray<EntityType, ComponentType>::RemoveDeletedData(const TRefCountPtr<FProducerTick<EntityType>>& RemovedTick,
		FEntityAccessor& EntityAccessor, const bool bIsProducerArray)
	{
		// Entities deleted on the retiring tick carry its (transient) Deleted tag; drop their component data.
		for (auto It = RemovedTick->EntityAccessor.EntityTag(EEntityTagType::Deleted).IterateSetBits(); It; ++It)
		{
			const int32 EntityIndex = It.GetIndex();
			if (RemoveComponentData(EntityIndex, EntityAccessor))
			{
				EntityAccessor.RemoveComponentData(TypeId, EntityIndex);
				if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
				{
					if (bIsProducerArray)
					{
						UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][%ls][Component=%d][Tick=%d]-Removing game component",
							EntityType::DebugName, EntityIndex, GetDebugName(), EntityAccessor.GetComponentOffset(TypeId, EntityIndex), RemovedTick->TickIndex);
					}
					else
					{
						UE_LOGF(LogStateStream, Log, "[RT][%ls][Entity=%d][%ls][Component=%d][Tick=%d]-Removing render component",
							EntityType::DebugName, EntityIndex, GetDebugName(), EntityAccessor.GetComponentOffset(TypeId, EntityIndex), RemovedTick->TickIndex);
					}
				}
			}
		}
	}
	
	template <typename EntityType, typename ComponentType>
	void TComponentArray<EntityType, ComponentType>::CleanDirtyData(const TEntityArray<EntityType>& EntityArray, const TRefCountPtr<FProducerTick<EntityType>> ProducerTick) 
	{
		if (ProducerTick)
		{
			if (const TRefCountPtr<FProducerTick<EntityType>> NextTick = ProducerTick->NextTick)
			{
				if (NextTick->EntityAccessor.IsComponentValid(TypeId))
				{
					// All the game entity components modified in next tick and valid in game tick will be removed
					// (this producer array's scratch: CleanDirtyData runs on the producer thread)
					FChunkedBitArray& DirtyInstances = ScratchDirtyBits;
					DirtyInstances.CopyFrom(EntityArray.EntityState.GetValidItems());
					DirtyInstances.CombineWithBitwiseAND(NextTick->EntityAccessor.ComponentTags[
						static_cast<uint8>(EComponentTagType::Dirty)][TypeId]);
					
					for (auto It = DirtyInstances.IterateSetBits(); It; ++It)
					{
						const int32 EntityIndex = It.GetIndex();
						
						if (ProducerTick->EntityAccessor.HasEntityTag(EEntityTagType::Deleted, EntityIndex) ||
							NextTick->EntityAccessor.HasEntityTag(EEntityTagType::Created, EntityIndex))
						{
							continue;
						}
						
						const int32 ProducerOffset = ProducerTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex);
						const int32 NextOffset = NextTick->EntityAccessor.GetComponentOffset(TypeId, EntityIndex);
							
						if (NextOffset != INDEX_NONE && ProducerOffset != INDEX_NONE && NextOffset != ProducerOffset && ComponentState.IsValidIndex(ProducerOffset))
						{
							ComponentState.RemoveAt(ProducerOffset);
							ProducerTick->EntityAccessor.RemoveComponentData(TypeId, EntityIndex);
							
							if (CanDebugStateStream() && CanDebugEntity<EntityType>(EntityIndex))
							{
								UE_LOGF(LogStateStream, Log, "[GT][%ls][Entity=%d][%ls][Component=%d][Tick=%d]-Cleaning game component",
									EntityType::DebugName, EntityIndex, GetDebugName(), ProducerOffset, ProducerTick->TickIndex);
							}
						}
					}
					RemoveDeletedData(ProducerTick, ProducerTick->EntityAccessor, true);
					
					
				}
			}
		}
	}
}
