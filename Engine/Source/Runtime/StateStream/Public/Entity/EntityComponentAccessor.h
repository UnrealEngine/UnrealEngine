// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.

#include "Async/Mutex.h"
#include "Containers/Pow2ChunkedArray.h"
#include "Containers/ChunkedBitArray.h"
#include "Entity/EntityComponentUtils.h"

namespace UE::StateStream::Private
{
	/** List of component/tag entity offsets and mask that could be used while querying the system */
	struct FEntityAccessor
	{
		/** Per component type, the per-entity component offsets (INDEX_NONE when absent). Both levels are
		 *  bucket-stable FPow2ChunkedArray (existing data never moves, new buckets published by CAS), so
		 *  element reads/writes are lock-free against concurrent growth. Grow-to-cover by dense TypeId;
		 *  offsets are never freed (high-water) - the component VALUES live in ComponentState and are
		 *  still reclaimed there. */
		FPow2ChunkedArray<FPow2ChunkedArray<int32>> ComponentOffsets;

		/** For each component and mask type the per-entity mask bits - same bucket-stable scheme */
		FPow2ChunkedArray<FChunkedBitArray> ComponentTags[static_cast<uint8>(EComponentTagType::Num)];

		/** One bit per component TypeId: set once EnsureComponentCapacity has registered the component on
		 *  this accessor. Replaces deriving "component in use" from the physical container extent (which
		 *  grow-to-cover made coarse). Carried by copy/combine. */
		FChunkedBitArray ValidComponents;

		/** Per entity-tag id (built-in EEntityTagType, then GetTagTypeId ids), the entities tagged on THIS tick.
		 *  Transient: not copied across ticks, so each tag event is consumed exactly once. */
		FPow2ChunkedArray<FChunkedBitArray> EntityTags;

		/** Element access on this accessor is fully LOCK-FREE (bucket-stable containers + atomic bit/int
		 *  writes). This lock survives for exactly one thing: GROWTH - taken exclusively, and only when a
		 *  lock-free monotonic probe (HasComponentCapacity / HasEntityCapacity / HasTagCapacity) fails
		 *  (rare: first touch of a new component / entity high-water / tag). Readers stay lock-free during
		 *  growth; the lock just serializes concurrent growers, which keeps FChunkedBitArray::PadToNum
		 *  single-threaded as it requires. CombineEntityTags' non-atomic bulk rewrite is UNLOCKED - its
		 *  safety rests on FRAME ORDERING (only called by InterpolateConsumerData, which precedes every
		 *  reader in FScene::UpdateAllPrimitiveSceneInfos); see the comments there and in GetComponentData.
		 *  Mutable so future const growers could take it. */
		mutable UE::FMutex StructuralLock;
		
		FEntityAccessor() { InitBuiltinEntityTags(); }
		FEntityAccessor(const FEntityAccessor& Other);

		/** INVARIANT: the built-in entity tags (Dirty/Created/Deleted) always exist on every accessor -
		 *  established at construction, so readers can index them unconditionally (a tag with zero words
		 *  simply iterates as empty). Dynamic tag ids beyond EEntityTagType::Num are grown on demand. */
		void InitBuiltinEntityTags()
		{
			while (EntityTags.Num() < static_cast<uint32>(EEntityTagType::Num))
			{
				EntityTags.AddDefaulted();
			}
		}
    
		/** Assignment operator */
		FEntityAccessor& operator=(const FEntityAccessor& Other);

		/** Tick copy-forward (OpenCurrentTick): copies the persistent topology from the previous tick,
		 *  REUSING this accessor's existing allocations (in-place copy-assign - allocation-free when the
		 *  tick object is recycled from the pool). Unlike operator=:
		 *   - the Dirty component tags are NOT copied - a fresh tick starts clean - only capacity-matched
		 *     and word-cleared (this replaces the former O(entities x components) per-entity reset loop);
		 *   - transient EntityTags are cleared, never carried (same as operator=).
		 *  Single-threaded: the open tick is not yet visible to parallel workers or the render thread. */
		void CopyForwardFrom(const FEntityAccessor& Other);
	
		/** Ensure the components data are big enough to include the entity index for a given component id */
		void EnsureComponentCapacity(const int32 ComponentIndex, const int32 EntityIndex);

		/** Ensure the tag/component data are big enough to include the entity index */
		void EnsureEntityCapacity(const int32 EntityIndex);

		/** Ensure ONE entity-tag id covers the entity (outer grow-to-cover + inner pad). Caller holds the
		 *  exclusive StructuralLock after a failed HasTagCapacity probe. Idempotent. */
		void EnsureTagCapacity(const int32 TagId, const int32 EntityIndex);

		/** Lock-free monotonic probe: true if EnsureComponentCapacity(ComponentIndex, EntityIndex) would be
		 *  a no-op. Callers take the exclusive StructuralLock and call it only when this fails. */
		bool HasComponentCapacity(const int32 ComponentIndex, const int32 EntityIndex) const;

		/** Lock-free monotonic probe for EnsureEntityCapacity. Probes tag id 0 (always present - see
		 *  InitBuiltinEntityTags), which EnsureEntityCapacity pads LAST - so a passing probe means every
		 *  mask/tag it would touch is already grown. */
		bool HasEntityCapacity(const int32 EntityIndex) const
		{
			return EntityIndex < EntityTags[0].Num();
		}

		/** Lock-free monotonic probe for EnsureTagCapacity (one tag id) */
		bool HasTagCapacity(const int32 TagId, const int32 EntityIndex) const
		{
			const FChunkedBitArray* Tag = EntityTags.GetPtr(static_cast<uint32>(TagId));
			return Tag && EntityIndex < Tag->Num();
		}
		
		/** Check if the topology has the mask on given a component and an entity index */
		template<EComponentTagType TagType>
		bool HasComponentTag(const int32 ComponentIndex, const int32 EntityIndex) const;
		
		/** Reset all the components masks to a given value */
		template<EComponentTagType TagType>
		void ResetComponentsTags(const int32 EntityIndex, const bool bTagValue);
		
		/** Remove the component offsets for a given entity index */
		void RemoveComponentOffsets(const int32 EntityIndex);
		
		/** Get the component offset given an entity index and a component index */
		int32 GetComponentOffset(const int32 ComponentIndex, const int32 EntityIndex) const;
		
		/** Set the component offset given an entity index and a component index */
		void SetComponentOffset(const int32 ComponentIndex, const int32 EntityIndex, const int32 ComponentOffset);
		
		/** Remove the component data */
		void RemoveComponentData(const int32 ComponentIndex, const int32 EntityIndex);
		
		/** Remove all the entity data for a given index */
		void RemoveEntityData(const int32 EntityIndex);
		
		/** Combine all the entity topology tags with other ones */
		void CombineEntityTags(const FEntityAccessor& EntityAccessor, const ETagCombineType CombineType);

		/** OR one component tag type of EntityAccessor into this one, leaving the other tag types untouched */
		template<EComponentTagType TagType>
		void CombineComponentTags(const FEntityAccessor& EntityAccessor);

		/** Set the component mask value */
		template<EComponentTagType TagType>
		void SetComponentTag(const int32 ComponentIndex, const int32 EntityIndex, const bool bTagValue);

		/** Check if the component is valid */
		bool IsComponentValid(const int32 ComponentIndex) const;

		/** Dirty every component the entity currently has valid (used when an entity is removed) */
		void MarkAllValidComponentsDirty(const int32 EntityIndex);

		/** Set / clear / query a transient per-tick entity tag by id. Set/Clear are atomic and need the tag
		 *  sized via EnsureEntityCapacity / EnsureTagCapacity; Has tolerates out-of-range ids. */
		void SetEntityTag(const int32 TagId, const int32 EntityIndex)
		{
			EntityTags[static_cast<uint32>(TagId)].SetBit(EntityIndex);
		}
		void SetEntityTag(const EEntityTagType TagType, const int32 EntityIndex)
		{
			SetEntityTag(static_cast<int32>(TagType), EntityIndex);
		}
		void ClearEntityTag(const int32 TagId, const int32 EntityIndex)
		{
			EntityTags[static_cast<uint32>(TagId)].ClearBit(EntityIndex);
		}
		void ClearEntityTag(const EEntityTagType TagType, const int32 EntityIndex)
		{
			ClearEntityTag(static_cast<int32>(TagType), EntityIndex);
		}
		bool HasEntityTag(const int32 TagId, const int32 EntityIndex) const
		{
			const FChunkedBitArray* Tag = EntityTags.GetPtr(static_cast<uint32>(TagId));
			return Tag && Tag->IsSet(EntityIndex);
		}
		bool HasEntityTag(const EEntityTagType TagType, const int32 EntityIndex) const
		{
			return HasEntityTag(static_cast<int32>(TagType), EntityIndex);
		}
		/** By-ref access for the BUILT-IN tags (guaranteed present once EnsureEntityCapacity ran) */
		const FChunkedBitArray& EntityTag(const EEntityTagType TagType) const
		{
			return EntityTags[static_cast<uint32>(TagType)];
		}
		FChunkedBitArray& EntityTag(const EEntityTagType TagType)
		{
			return EntityTags[static_cast<uint32>(TagType)];
		}
		/** Publish/bounds-tolerant tag access by id (nullptr when the tag isn't present on this accessor) */
		const FChunkedBitArray* GetEntityTagPtr(const int32 TagId) const
		{
			return EntityTags.GetPtr(static_cast<uint32>(TagId));
		}
		/** Number of tag ids present on this accessor (monotonic atomic read) */
		int32 NumEntityTags() const
		{
			return static_cast<int32>(EntityTags.Num());
		}

		/** Bytes of per-entity topology (component offsets and tag bits) held here, which OpenCurrentTick copies
		 *  forward on every tick. Counts live elements, not the power-of-two bucket slack. */
		uint64 GetTopologySize() const
		{
			uint64 TopologySize = 0;
			for (uint32 ComponentIndex = 0, NumComponents = ComponentOffsets.Num(); ComponentIndex < NumComponents; ++ComponentIndex)
			{
				TopologySize += uint64(ComponentOffsets[ComponentIndex].Num()) * sizeof(int32);
			}
			for (const FPow2ChunkedArray<FChunkedBitArray>& Tags : ComponentTags)
			{
				for (uint32 ComponentIndex = 0, NumComponents = Tags.Num(); ComponentIndex < NumComponents; ++ComponentIndex)
				{
					TopologySize += uint64(Tags[ComponentIndex].GetNumWords()) * sizeof(uint64);
				}
			}
			return TopologySize;
		}
	};
	
	inline FEntityAccessor::FEntityAccessor(const FEntityAccessor& Other)
		: ComponentOffsets(Other.ComponentOffsets) // deep copy (FPow2ChunkedArray copy semantics)
		// StructuralLock is default-constructed, not copied
	{
		for (uint8 TagTypeIndex = 0; TagTypeIndex < static_cast<uint8>(EComponentTagType::Num); ++TagTypeIndex)
		{
			ComponentTags[TagTypeIndex] = Other.ComponentTags[TagTypeIndex];
		}
		ValidComponents = Other.ValidComponents;
		// EntityTags are transient (per-tick) and intentionally NOT copied - a new accessor starts with
		// the built-ins present but empty (the invariant), and no dynamic tags.
		InitBuiltinEntityTags();
	}

	inline FEntityAccessor& FEntityAccessor::operator=(const FEntityAccessor& Other)
	{
		if (this != &Other)
		{
			ComponentOffsets = Other.ComponentOffsets;
			for (uint8 TagTypeIndex = 0; TagTypeIndex < static_cast<uint8>(EComponentTagType::Num); ++TagTypeIndex)
			{
				ComponentTags[TagTypeIndex] = Other.ComponentTags[TagTypeIndex];
			}
			ValidComponents = Other.ValidComponents;
			// EntityTags are transient: Other's are not copied. This accessor keeps its own tag arrays
			// (and their capacity) with every bit cleared. OpenCurrentTick uses CopyForwardFrom, not this.
			for (uint32 EntityTagIndex = 0, Num = EntityTags.Num(); EntityTagIndex < Num; ++EntityTagIndex)
			{
				EntityTags[EntityTagIndex].ClearAllBits();
			}
			// StructuralLock stays as-is - each instance owns its own lock
		}
		return *this;
	}

	inline void FEntityAccessor::CopyForwardFrom(const FEntityAccessor& Other)
	{
		ComponentOffsets = Other.ComponentOffsets;
		ComponentTags[static_cast<uint8>(EComponentTagType::Valid)] = Other.ComponentTags[static_cast<uint8>(EComponentTagType::Valid)];

		// Dirty: capacity-match only (lock-free capacity probes and tag writes need the coverage), content
		// starts clean - per-component whole-word clears instead of copying bits we are about to discard.
		FPow2ChunkedArray<FChunkedBitArray>& Dirty = ComponentTags[static_cast<uint8>(EComponentTagType::Dirty)];
		const FPow2ChunkedArray<FChunkedBitArray>& OtherDirty = Other.ComponentTags[static_cast<uint8>(EComponentTagType::Dirty)];
		while (Dirty.Num() < OtherDirty.Num())
		{
			Dirty.AddDefaulted();
		}
		for (uint32 ComponentIndex = 0, Num = OtherDirty.Num(); ComponentIndex < Num; ++ComponentIndex)
		{
			FChunkedBitArray& DirtyBits = Dirty[ComponentIndex];
			DirtyBits.PadToNum(OtherDirty[ComponentIndex].Num());
			DirtyBits.ClearAllBits();
		}

		ValidComponents = Other.ValidComponents;

		// Transient tags: cleared, never carried. Capacity is retained (pooled ticks keep their words).
		for (uint32 EntityTagIndex = 0, Num = EntityTags.Num(); EntityTagIndex < Num; ++EntityTagIndex)
		{
			EntityTags[EntityTagIndex].ClearAllBits();
		}
	}

	// FEntityAccessor element methods below are LOCK-FREE: bucket-stable containers tolerate concurrent
	// growth, bit/int element writes are atomic, and all bounds reads are monotonic. Growth goes through
	// Ensure*Capacity under the exclusive StructuralLock (callers probe Has*Capacity first). The
	// non-atomic bulk mutators (CombineEntityTags / CopyForwardFrom) rely on frame ordering / the open
	// tick being unshared.
	inline bool FEntityAccessor::IsComponentValid(const int32 ComponentIndex) const
	{
		return ValidComponents.IsSet(ComponentIndex);
	}

	inline bool FEntityAccessor::HasComponentCapacity(const int32 ComponentIndex, const int32 EntityIndex) const
	{
		for (uint8 TagIndex = 0; TagIndex < static_cast<uint8>(EComponentTagType::Num); ++TagIndex)
		{
			const FChunkedBitArray* Tag = ComponentTags[TagIndex].GetPtr(ComponentIndex);
			if (!Tag || Tag->Num() <= EntityIndex)
			{
				return false;
			}
		}
		const FPow2ChunkedArray<int32>* Offsets = ComponentOffsets.GetPtr(ComponentIndex);
		return Offsets && Offsets->IsValidIndex(EntityIndex);
	}

	inline void FEntityAccessor::CombineEntityTags(const FEntityAccessor& EntityAccessor, const ETagCombineType CombineType)
	{
		// Non-atomic rewrite, lock-free only because its sole caller (InterpolateConsumerData) runs before
		// every reader of these masks in the consumer frame. Outer containers never shrink.
		for (uint8 TagIndex = 0; TagIndex < static_cast<uint8>(EComponentTagType::Num); ++TagIndex)
		{
			const uint32 OtherNum = EntityAccessor.ComponentTags[TagIndex].Num();
			while (ComponentTags[TagIndex].Num() < OtherNum)
			{
				ComponentTags[TagIndex].AddDefaulted();
			}
			for (uint32 ComponentIndex = 0; ComponentIndex < OtherNum; ++ComponentIndex)
			{
				const FChunkedBitArray& ComponentTag = EntityAccessor.ComponentTags[TagIndex][ComponentIndex];
				switch(CombineType)
				{
					case ETagCombineType::Equal:
						ComponentTags[TagIndex][ComponentIndex] = ComponentTag;
						break;
					case ETagCombineType::Or:
						ComponentTags[TagIndex][ComponentIndex].CombineWithBitwiseOR(ComponentTag);
						break;
					case ETagCombineType::And:
						ComponentTags[TagIndex][ComponentIndex].CombineWithBitwiseAND(ComponentTag);
						break;
					default:
						break;
				}
			}
			// Equal must also clear components we have that the source lacks (grow-to-cover can't shrink)
			if (CombineType == ETagCombineType::Equal)
			{
				for (uint32 ComponentIndex = OtherNum; ComponentIndex < ComponentTags[TagIndex].Num(); ++ComponentIndex)
				{
					ComponentTags[TagIndex][ComponentIndex].ClearAllBits();
				}
			}
		}
		// Track which components the combined window uses
		switch(CombineType)
		{
			case ETagCombineType::Equal:
				ValidComponents = EntityAccessor.ValidComponents;
				break;
			case ETagCombineType::Or:
				ValidComponents.CombineWithBitwiseOR(EntityAccessor.ValidComponents);
				break;
			case ETagCombineType::And:
				ValidComponents.CombineWithBitwiseAND(EntityAccessor.ValidComponents);
				break;
			default:
				break;
		}
	}

	template<EComponentTagType TagType>
	inline void FEntityAccessor::CombineComponentTags(const FEntityAccessor& EntityAccessor)
	{
		// Non-atomic like CombineEntityTags, under the same frame ordering
		FPow2ChunkedArray<FChunkedBitArray>& Tags = ComponentTags[static_cast<uint8>(TagType)];
		const FPow2ChunkedArray<FChunkedBitArray>& OtherTags = EntityAccessor.ComponentTags[static_cast<uint8>(TagType)];
		while (Tags.Num() < OtherTags.Num())
		{
			Tags.AddDefaulted();
		}
		for (uint32 ComponentIndex = 0, NumComponents = OtherTags.Num(); ComponentIndex < NumComponents; ++ComponentIndex)
		{
			Tags[ComponentIndex].CombineWithBitwiseOR(OtherTags[ComponentIndex]);
		}
	}

	inline void FEntityAccessor::RemoveEntityData(const int32 EntityIndex)
	{
		// Lock-free: atomic mask clears + INDEX_NONE offset stores; nothing is freed or moved.
		ResetComponentsTags<EComponentTagType::Dirty>(EntityIndex, false);
		ResetComponentsTags<EComponentTagType::Valid>(EntityIndex, false);
		RemoveComponentOffsets(EntityIndex);
	}

	inline void FEntityAccessor::RemoveComponentOffsets(const int32 EntityIndex)
	{
		// Lock-free: offsets are never freed (high-water); removing just voids the slots.
		for (uint32 ComponentIndex = 0, Num = ComponentOffsets.Num(); ComponentIndex < Num; ++ComponentIndex)
		{
			if (FPow2ChunkedArray<int32>* Offsets = ComponentOffsets.GetPtr(ComponentIndex))
			{
				if (int32* Slot = Offsets->GetPtr(EntityIndex))
				{
					*Slot = INDEX_NONE;
				}
			}
		}
	}

	inline int32 FEntityAccessor::GetComponentOffset(const int32 ComponentIndex, const int32 EntityIndex) const
	{
		// Lock-free: bucket-tolerant reads; absent/unsized slots read as INDEX_NONE.
		const FPow2ChunkedArray<int32>* Offsets = ComponentOffsets.GetPtr(ComponentIndex);
		return Offsets ? Offsets->GetOr(EntityIndex, INDEX_NONE) : INDEX_NONE;
	}

	inline void FEntityAccessor::SetComponentOffset(const int32 ComponentIndex, const int32 EntityIndex, const int32 ComponentOffset)
	{
		// Lock-free: the slot was sized by EnsureComponentCapacity; a plain int store (distinct entities
		// never alias a slot) followed by atomic mask bit sets.
		if (FPow2ChunkedArray<int32>* Offsets = ComponentOffsets.GetPtr(ComponentIndex))
		{
			if (int32* Slot = Offsets->GetPtr(EntityIndex))
			{
				*Slot = ComponentOffset;
			}
		}
		SetComponentTag<EComponentTagType::Dirty>(ComponentIndex, EntityIndex, true);
		SetComponentTag<EComponentTagType::Valid>(ComponentIndex, EntityIndex, true);
	}

	inline void FEntityAccessor::RemoveComponentData(const int32 ComponentIndex, const int32 EntityIndex)
	{
		// Lock-free: voids the offset slot and clears the mask bits; nothing is freed or moved.
		if (FPow2ChunkedArray<int32>* Offsets = ComponentOffsets.GetPtr(ComponentIndex))
		{
			if (int32* Slot = Offsets->GetPtr(EntityIndex))
			{
				*Slot = INDEX_NONE;
			}
		}
		SetComponentTag<EComponentTagType::Dirty>(ComponentIndex, EntityIndex, false);
		SetComponentTag<EComponentTagType::Valid>(ComponentIndex, EntityIndex, false);
	}

	template<EComponentTagType TagType>
	inline void FEntityAccessor::SetComponentTag(const int32 ComponentIndex, const int32 EntityIndex, const bool bTagValue)
	{
		if (FChunkedBitArray* Tag = ComponentTags[static_cast<uint8>(TagType)].GetPtr(ComponentIndex))
		{
			if (Tag->IsValidIndex(EntityIndex))
			{
				if (bTagValue)
				{
					Tag->SetBit(EntityIndex);
				}
				else
				{
					Tag->ClearBit(EntityIndex);
				}
			}
		}
	}

	template<EComponentTagType TagType>
	inline void FEntityAccessor::ResetComponentsTags(const int32 EntityIndex, const bool bTagValue)
	{
		FPow2ChunkedArray<FChunkedBitArray>& TagComponents = ComponentTags[static_cast<uint8>(TagType)];
		for (uint32 ComponentIndex = 0, Num = TagComponents.Num(); ComponentIndex < Num; ++ComponentIndex)
		{
			FChunkedBitArray* TagBits = TagComponents.GetPtr(ComponentIndex);
			if (TagBits && TagBits->IsValidIndex(EntityIndex))
			{
				if (bTagValue)
				{
					TagBits->SetBit(EntityIndex);
				}
				else
				{
					TagBits->ClearBit(EntityIndex);
				}
			}
		}
	}

	inline void FEntityAccessor::EnsureEntityCapacity(const int32 EntityIndex)
	{
		// Growth - caller holds the exclusive StructuralLock (after a failed HasEntityCapacity probe).
		// Order matters: grow the component masks FIRST and the tags LAST, because HasEntityCapacity
		// probes the tags - a passing probe must imply everything else is already grown.
		for (uint8 TagIndex = 0; TagIndex < static_cast<uint8>(EComponentTagType::Num); ++TagIndex)
		{
			for (uint32 ComponentIndex = 0, Num = ComponentTags[TagIndex].Num(); ComponentIndex < Num; ++ComponentIndex)
			{
				FChunkedBitArray& ComponentTag = ComponentTags[TagIndex][ComponentIndex];
				if (ComponentTag.Num() <= EntityIndex)
				{
					ComponentTag.PadToNum(EntityIndex + 1);
				}
			}
		}
		// Size the transient per-tick tags to cover this entity so SetEntityTag is a lock-free bit set.
		// The built-ins always exist (InitBuiltinEntityTags); pad every present tag (dynamic included)
		// in DESCENDING id order so tag id 0 - the HasEntityCapacity probe - is published last.
		for (uint32 TagId = EntityTags.Num(); TagId-- > 0;)
		{
			FChunkedBitArray& Tag = EntityTags[TagId];
			if (Tag.Num() <= EntityIndex)
			{
				Tag.PadToNum(EntityIndex + 1);
			}
		}
	}

	inline void FEntityAccessor::EnsureTagCapacity(const int32 TagId, const int32 EntityIndex)
	{
		// Growth - caller holds the exclusive StructuralLock (after a failed HasTagCapacity probe).
		// Idempotent; grow-to-cover the bucket-stable outer, pad the one tag's bits to the entity.
		// GrowToNumConstructed: tags must be constructed before the count publish so lock-free probes
		// (GetEntityTagPtr / HasTagCapacity) racing this grow never read an unconstructed bitset.
		EntityTags.GrowToNumConstructed(TagId + 1, FChunkedBitArray());
		FChunkedBitArray& Tag = EntityTags[static_cast<uint32>(TagId)];
		if (Tag.Num() <= EntityIndex)
		{
			Tag.PadToNum(EntityIndex + 1);
		}
	}

	inline void FEntityAccessor::EnsureComponentCapacity(const int32 ComponentIndex, const int32 EntityIndex)
	{
		// Growth - caller holds the exclusive StructuralLock (after a failed HasComponentCapacity probe).
		// Idempotent: safe to re-run after losing a probe race. Grow-to-cover the bucket-stable outers.
		// All growth uses GrowToNumConstructed (elements constructed BEFORE the count publish) so the
		// lock-free HasComponentCapacity / GetComponentOffset probes racing this grow either fail - and
		// serialize here - or see fully initialized slots. Add/AddDefaulted would publish the count
		// first and let a racing prober read an unconstructed slot (a real, test-caught corruption:
		// a garbage offset that passes IsValidIndex silently redirects a component write).
		for (uint8 TagIndex = 0; TagIndex < static_cast<uint8>(EComponentTagType::Num); ++TagIndex)
		{
			ComponentTags[TagIndex].GrowToNumConstructed(ComponentIndex + 1, FChunkedBitArray());
			FChunkedBitArray& ComponentTag = ComponentTags[TagIndex][ComponentIndex];
			if (ComponentTag.Num() <= EntityIndex)
			{
				ComponentTag.PadToNum(EntityIndex + 1);
			}
		}
		ComponentOffsets.GrowToNumConstructed(ComponentIndex + 1, FPow2ChunkedArray<int32>());
		FPow2ChunkedArray<int32>& Offsets = ComponentOffsets[ComponentIndex];
		Offsets.GrowToNumConstructed(EntityIndex + 1, INDEX_NONE);
		// Publish the component as registered on this accessor (drives IsComponentValid)
		ValidComponents.PadToNum(ComponentIndex + 1);
		ValidComponents.SetBit(ComponentIndex);
	}

	template<EComponentTagType TagType>
	inline bool FEntityAccessor::HasComponentTag(const int32 ComponentIndex, const int32 EntityIndex) const
	{
		const FChunkedBitArray* Tag = ComponentTags[static_cast<uint8>(TagType)].GetPtr(ComponentIndex);
		return Tag && Tag->IsSet(EntityIndex);
	}

	inline void FEntityAccessor::MarkAllValidComponentsDirty(const int32 EntityIndex)
	{
		// Lock-free: monotonic count read + per-component atomic bit ops.
		const uint32 NumComponents = ComponentTags[static_cast<uint8>(EComponentTagType::Valid)].Num();
		for (uint32 ComponentIndex = 0; ComponentIndex < NumComponents; ++ComponentIndex)
		{
			if (HasComponentTag<EComponentTagType::Valid>(ComponentIndex, EntityIndex))
			{
				SetComponentTag<EComponentTagType::Dirty>(ComponentIndex, EntityIndex, true);
			}
		}
	}
}
