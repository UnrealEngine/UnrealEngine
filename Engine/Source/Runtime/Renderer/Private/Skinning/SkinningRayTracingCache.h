// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "RenderGraphDefinitions.h"
#include "RHIDefinitions.h"
#include "Skinning/SkinningCacheStorage.h"
#include "Skinning/SkinningTransformProvider.h"
#include "SkinningSceneExtensionInterface.h"

class FInstanceSceneDataBuffers;
class FRDGBuilder;
class FSkeletalMeshObject;

/**
 * Picks the slots to skin and build or refit each frame within a triangle budget. Unbuilt active slots come first, resuming
 * after the last entry served; the remaining budget round-robins over the built slots of gathered entries, each at most once
 * per call. At least one slot is scheduled when any work exists.
 */
class FSkinningRayTracingScheduler
{
public:
	struct FEntry
	{
		/** One bit per slot, same length; built slots are always active. Null for removed entries. */
		const TBitArray<>* ActiveBits = nullptr;
		const TBitArray<>* BuiltBits = nullptr;
		uint32 NumTrianglesPerSlot = 0;

		/** Built slots are only refit while set. */
		bool bGathered = false;
	};

	struct FWork
	{
		int32 EntryIndex = INDEX_NONE;
		uint32 Slot = 0;
		bool bInitialBuild = false;
	};

	/** A budget of zero is unlimited. */
	void Schedule(TConstArrayView<FEntry> Entries, uint32 TriangleBudget, TArray<FWork>& OutWork);

private:
	int32 BuildCursorEntry = 0;
	int32 CursorEntry = 0;
	uint32 CursorSlot = 0;
};

#if RHI_RAYTRACING

/**
 * Skins the coarsest LOD of instanced skinned meshes once per active transform slot (animation index) and keeps one BLAS
 * per active slot, shared by every instance playing that slot. Primitives batched onto one transform allocation share an
 * entry. Each active slot owns a block of a shared page and the BLAS built over it for life; inactive slots cost nothing.
 * All cache work happens in Update; GetView only reads, apart from recording the primitive's gather frame.
 *
 * Invariants (r.Skinning.RayTracingCache.Audit): a slot with view geometry is active and built; a slot's BLAS points at its
 * own block.
 */
class FSkinningRayTracingCache
{
public:
	FSkinningRayTracingCache();
	~FSkinningRayTracingCache();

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

	/**
	 * [Scene update, after SetRequestedActiveSlots] Applies active slot changes, records the skin and build passes, exposes
	 * newly built slots to views and releases idle storage.
	 */
	void Update(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef SkinningHeaders, FRDGBufferSRVRef BoneTransforms);

	/** [Ray tracing gather] Also records the primitive's gather frame. */
	FSkinningRayTracingView GetView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const;

private:
	struct FEntry;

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

	// One skin dispatch: the slots of one entry in one page.
	struct FDispatch
	{
		const FEntry* Entry = nullptr;
		TRefCountPtr<FRHIUnorderedAccessView> OutputUAV;
		int32 PageIndex = INDEX_NONE;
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
	TUniquePtr<FEntry> CreateEntry(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, ECreateResult& OutResult) const;
	void RemoveEntry(int32 EntryIndex);
	void ReleaseRemovedEntries(uint32 FrameNumber);
	void ResizeEntry(int32 EntryIndex, uint32 NumSlots);
	void ReconcileEntry(FRHICommandListBase& RHICmdList, int32 EntryIndex);
	void RecordPasses(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef SkinningHeaders, FRDGBufferSRVRef BoneTransforms, TConstArrayView<FSkinningRayTracingScheduler::FWork> Work);
	void UpdateFallbackInstances(FPrimitive& Primitive) const;
	void MarkBuiltSlotsChanged(FEntry& Entry);
	void AddPrimitiveRecord(int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, int32 EntryIndex);

#if !UE_BUILD_SHIPPING
	void Audit() const;
#endif

	struct FRemovedEntry
	{
		TUniquePtr<FEntry> Entry;
		uint32 RemovedFrame = 0;
	};

	FSkinningCacheStorage Storage;
	TSparseArray<TUniquePtr<FEntry>> Entries;

	// Views and passes of the removal frame can still reference these entries' BLASes and blocks.
	TArray<FRemovedEntry> RemovedEntries;
	TMap<int32, FPrimitive> Primitives;

	// Indexed by primitive index; only resized in AddPrimitive. GetView writes only its own primitive's element.
	mutable TArray<uint32> LastGatheredFrames;
	TMap<FSkinningAssetBatchKey, int32> BatchEntries;
	TMap<int32, FPendingPrimitive> PendingPrimitives;
	TSet<int32> DirtyInstancePrimitives;
	TSet<int32> DirtyFallbackPrimitives;

	// Entries whose active slots differ from the requested ones; kept until they match (allocation failures retry).
	TSet<int32> ReconcileEntries;

	FSkinningRayTracingScheduler Scheduler;
	uint32 LastScheduledFrame = MAX_uint32;
	uint32 LastReleaseFrame = MAX_uint32;

	uint64 TotalSlots = 0;
	uint64 TotalBuiltSlots = 0;
	uint64 TotalGeometryBytes = 0;
	bool bReportedAllocationFailure = false;
};

#endif // RHI_RAYTRACING
