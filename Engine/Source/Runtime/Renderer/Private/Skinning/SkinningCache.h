// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "RenderGraphDefinitions.h"
#include "RHIDefinitions.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "SceneRenderingAllocator.h"
#include "Skinning/SkinningCacheStorage.h"
#include "Skinning/SkinningTransformProvider.h"
#include "SkinningSceneExtensionInterface.h"

class FInstanceSceneDataBuffers;
class FRDGBuilder;
class FSkeletalMeshObject;

struct FSkinningCacheSlotRef
{
	int32 EntryIndex = INDEX_NONE;
	uint32 Slot = 0;

	bool operator==(const FSkinningCacheSlotRef& Other) const
	{
		return EntryIndex == Other.EntryIndex && Slot == Other.Slot;
	}
};

using FSkinningCacheSlotRefArray = TArray<FSkinningCacheSlotRef, SceneRenderingAllocator>;

/** One ray tracing entry's slots for the selection functions; null bits = removed entry. */
struct FSkinningCacheRayTracingEntrySlots
{
	const TBitArray<>* ActiveBits = nullptr;
	const TBitArray<>* BuiltBits = nullptr;
	uint32 NumTrianglesPerSlot = 0;

	/** Only filled in for refit selection. */
	bool bGatheredThisFrame = false;
};

struct FSkinningCacheRayTracingInitialBuilds
{
	TArray<FSkinningCacheSlotRef> Slots;

	int32 NextCursor = 0;
};

/** One skin dispatch: Slots[FirstSlot, FirstSlot + NumSlots) of one entry in one page. */
struct FSkinningCacheSkinDispatch
{
	int32 EntryIndex = INDEX_NONE;
	int32 PageIndex = INDEX_NONE;
	int32 FirstSlot = 0;
	int32 NumSlots = 0;
};

namespace UE::SkinningCache
{
	inline uint64 PackSlotRef(const FSkinningCacheSlotRef& Ref)
	{
		return (uint64(uint32(Ref.EntryIndex)) << 32) | Ref.Slot;
	}

	inline FSkinningCacheSlotRef UnpackSlotRef(uint64 UserData)
	{
		return { int32(uint32(UserData >> 32)), uint32(UserData) };
	}

	/** Unbuilt active slots from Cursor within TriangleCap (0 = unlimited), at least one; round robin across entries when capped. */
	void SelectRayTracingInitialBuilds(TConstArrayView<FSkinningCacheRayTracingEntrySlots> EntrySlots, int32 Cursor, uint64 TriangleCap, FSkinningCacheRayTracingInitialBuilds& Out);

	/** Built slots of entries gathered this frame and not yet updated this frame; returns how many were already updated. */
	int32 SelectRayTracingRefitCandidates(TConstArrayView<FSkinningCacheRayTracingEntrySlots> EntrySlots, TFunctionRef<bool(const FSkinningCacheSlotRef&)> IsUpdatedThisFrame, FSkinningCacheSlotRefArray& Out);

	/** Groups exactly Builds and GrantedRefits into one dispatch per entry and page. */
	void MakeSkinDispatches(TConstArrayView<FSkinningCacheSlotRef> Builds, TConstArrayView<FSkinningCacheSlotRef> GrantedRefits, TFunctionRef<int32(const FSkinningCacheSlotRef&)> GetPageIndex, FSkinningCacheSlotRefArray& OutSlots, TArray<FSkinningCacheSkinDispatch, SceneRenderingAllocator>& OutDispatches);
}

/** Ray tracing initial builds from their selection in the scene update until an update pass builds them; at most one selection per frame. */
class FSkinningCacheRayTracingPendingBuilds
{
public:
	/** Frame: GFrameCounterRenderThread. */
	void Select(TConstArrayView<FSkinningCacheRayTracingEntrySlots> EntrySlots, uint64 TriangleCap, uint64 Frame)
	{
		if (Frame == LastCommitFrame)
		{
			Clear();
			return;
		}

		UE::SkinningCache::SelectRayTracingInitialBuilds(EntrySlots, Cursor, TriangleCap, Pending);
	}

	TConstArrayView<FSkinningCacheSlotRef> GetSlots() const
	{
		return Pending.Slots;
	}

	int32 GetCursor() const
	{
		return Cursor;
	}

	void Commit(uint64 Frame)
	{
		// Nothing built: the round robin keeps its place.
		if (!Pending.Slots.IsEmpty())
		{
			LastCommitFrame = Frame;
			Cursor = Pending.NextCursor;
		}

		Clear();
	}

	/** For an entry that is removed (FirstSlot 0) or shrinks. */
	void RemoveSlots(int32 EntryIndex, uint32 FirstSlot)
	{
		Pending.Slots.RemoveAll([EntryIndex, FirstSlot](const FSkinningCacheSlotRef& Ref)
		{
			return Ref.EntryIndex == EntryIndex && Ref.Slot >= FirstSlot;
		});
	}

private:
	void Clear()
	{
		Pending.Slots.Reset();
	}

	FSkinningCacheRayTracingInitialBuilds Pending;
	int32 Cursor = 0;
	uint64 LastCommitFrame = MAX_uint64;
};

#if RHI_RAYTRACING

struct FSkinningCacheRayTracingEntryTable;

/**
 * Skinning cache of instanced skinned meshes, owned by the skinning scene extension. Today it has one consumer, ray tracing: it
 * skins the coarsest LOD once per active animation slot into FSkinningCacheVertex blocks and keeps one BLAS per slot, shared by the
 * slot's instances. UpdateForScene decides; AddDispatchPasses skins what the dynamic geometry manager builds, at most once per slot
 * per frame.
 *
 * Ray tracing slot states: Active (owns a page block and a BLAS), Pending (unbuilt, selected for this frame's builds, never
 * skipped), Built (BuiltBits; refit when gathered), Exposed (ExposedSlots[Slot].Geometry, gathered instead of the static fallback)
 * == Built || Pending.
 */
class FSkinningCache final : public IRayTracingExternalGeometryUpdater
{
public:
	FSkinningCache();
	virtual ~FSkinningCache();

	/**
	 * [Scene update] Registers the primitive, re-creates its entry when the mesh changes, or resizes it when only the slot count
	 * changes (existing slots are kept). NumSlots of zero unregisters it. Primitives passing the same BatchKey share one entry.
	 * bReportsActiveSlots: slots follow SetRequestedActiveSlots; otherwise every slot is active.
	 */
	void UpdatePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots);

	/** [Scene update] Unregisters the primitive. */
	void RemovePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex);

	/** [Scene update] Retries primitives whose render resources were not yet initialized when they were registered. */
	void UpdatePendingPrimitives(FRHICommandListBase& RHICmdList);

	/** [Scene update] Flags a registered primitive whose instance data changed, so its instances are regrouped by slot. */
	void MarkInstancesDirty(int32 PrimitiveIndex);

	/** [Scene update] Regroups the instances of newly registered and dirty primitives by transform slot. */
	void UpdateInstanceGroups(TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData);

	/** [Scene update] Sets the requested slots of the primitive's entry; one bit per slot. */
	void SetRequestedActiveSlots(int32 PrimitiveIndex, const FSkinningActiveSlotBits& Requested);

	/** [Scene update] Applies active slot changes and selects pending builds; no GPU work. */
	void UpdateForScene(FRHICommandListBase& RHICmdList);

	// IRayTracingExternalGeometryUpdater
	virtual void GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits) override;
	virtual void AddDispatchPasses(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags, const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
		TConstArrayView<FRayTracingExternalUpdateRequest> Builds,
		TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefits, TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs) override;

	/** [Ray tracing gather] Also records the primitive's gather frame. */
	FSkinningRayTracingView GetView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const;

private:
	struct FPrimitive
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		int32 EntryIndex = INDEX_NONE;

		// Instance indices sorted by slot; SlotOffsets has NumSlots + 2 entries, the last group holding out of range slots.
		TArray<uint32> InstanceIndices;
		TArray<uint32> SlotOffsets;

		// Instances of unbuilt and out of range slots, rebuilt when built slots or grouping change.
		TArray<uint32> FallbackInstanceIndices;
	};

	struct FPendingPrimitive
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		uint32 NumSlots = 0;
		TOptional<FSkinningAssetBatchKey> BatchKey;
		bool bReportsActiveSlots = false;
	};

	// A skin dispatch with the resources it binds, captured when the pass is added.
	struct FBoundSkinDispatch
	{
		const FSkinningCacheRayTracingEntryTable* Entry = nullptr;
		TRefCountPtr<FRHIUnorderedAccessView> OutputUAV;
		uint32 PrimitiveIndex = 0;
		uint32 SlotListOffset = 0;
		uint32 NumSlots = 0;
	};

	enum class ECreateResult : uint8
	{
		Created,
		NotReady,
		Unsupported
	};

	ECreateResult AddPrimitive(FRHICommandListBase& RHICmdList, int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots);
	TUniquePtr<FSkinningCacheRayTracingEntryTable> CreateEntry(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, ECreateResult& OutResult) const;
	void RemoveEntry(int32 EntryIndex);
	void ReleaseRemovedEntries(uint32 FrameNumber);
	void ResizeEntry(int32 EntryIndex, uint32 NumSlots);
	void ApplyRequestedSlots(FRHICommandListBase& RHICmdList, int32 EntryIndex);
	void UpdatePendingBuilds();
	void GetEntrySlots(bool bWithGatherState, TArray<FSkinningCacheRayTracingEntrySlots, SceneRenderingAllocator>& OutEntrySlots) const;
	void ResetSlot(FSkinningCacheRayTracingEntryTable& Entry, uint32 Slot);
	void UpdateFallbackInstances(FPrimitive& Primitive) const;
	void MarkExposureChanged(FSkinningCacheRayTracingEntryTable& Entry);
	void AddPrimitiveRecord(int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, int32 EntryIndex);

#if !UE_BUILD_SHIPPING
	void Audit() const;
#endif

	struct FRemovedEntry
	{
		TUniquePtr<FSkinningCacheRayTracingEntryTable> Entry;
		uint32 RemovedFrame = 0;
	};

	FSkinningCachePagedStorage RayTracingStorage;
	TSparseArray<TUniquePtr<FSkinningCacheRayTracingEntryTable>> Entries;

	// Views and passes of the removal frame can still reference these entries' BLASes and blocks.
	TArray<FRemovedEntry> RemovedEntries;
	TMap<int32, FPrimitive> Primitives;

	mutable TArray<uint32> LastGatheredFrames;
	TMap<FSkinningAssetBatchKey, int32> BatchEntries;
	TMap<int32, FPendingPrimitive> PendingPrimitives;
	TSet<int32> DirtyInstancePrimitives;
	TSet<int32> DirtyFallbackPrimitives;

	// Entries whose active slots differ from the requested ones; kept until they match (allocation failures retry).
	TSet<int32> PendingSlotChangeEntries;

	FSkinningCacheRayTracingPendingBuilds PendingBuilds;

	// For the skipped refits statistic.
	uint32 NumRefitRequests = 0;
	uint32 LastReleaseFrame = MAX_uint32;

	uint64 TotalSlots = 0;
	uint64 TotalBuiltSlots = 0;
	uint64 TotalGeometryBytes = 0;
	bool bReportedAllocationFailure = false;
};

#endif // RHI_RAYTRACING
