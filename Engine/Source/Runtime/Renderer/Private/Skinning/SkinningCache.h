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

namespace UE::SkinningCache
{
	struct FSlotRef;
	struct FBuildSelectionInput;
	struct FSkinDispatch;
	struct FViewSnapshot;
	struct FRayTracingCandidate;
	class FRayTracingInitialBuilds;
}

#if RHI_RAYTRACING

namespace UE::SkinningCache::Private
{
	struct FRayTracingLODTable;
	struct FSlotLODState;
	struct FSlotSet;
}

/**
 * Skins each admitted animation slot of instanced skinned meshes at its ray tracing LOD into FSkinningCacheVertex blocks, with one
 * BLAS per slot shared by the slot's instances. Slots compete for one scene-wide memory budget; the others trace the static fallback.
 *
 * Primitives with the same batch key share a slot set and its slots. A slot set creates a LOD table for each LOD that was resident while
 * it existed (unsupported LODs have none) and keeps it for its lifetime; a slot is active in its admitted LOD's table, and also in its
 * traced LOD's table until the admitted LOD is built.
 *
 * Slot states per table: Active (owns a block and a BLAS), Pending (unbuilt, selected for this frame's builds, never skipped),
 * Built (refit when gathered), Traced == Built || Pending.
 */
class FSkinningCache final : public IRayTracingExternalGeometryUpdater
{
public:
	using FViewSnapshot = UE::SkinningCache::FViewSnapshot;

	FSkinningCache();
	virtual ~FSkinningCache();

	// Registration (scene update, render thread)

	/**
	 * Registers, re-creates or unregisters the primitive. A mesh object, batch key or active slot mode change re-creates its slot set;
	 * a slot count change only resizes it; NumSlots 0 unregisters it. Without bReportsActiveSlots every slot counts as animated.
	 */
	void UpdatePrimitive(
		FRDGBuilder& GraphBuilder,
		int32 PrimitiveIndex,
		const FSkeletalMeshObject* MeshObject,
		uint32 NumSlots,
		const FSkinningAssetBatchKey* BatchKey,
		bool bReportsActiveSlots);

	/** Unregisters the primitive; its slot set and LOD tables go when its last primitive does. */
	void RemovePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex);

	/** Retries registrations whose mesh resources were not initialized yet. */
	void UpdatePendingPrimitives(FRHICommandListBase& RHICmdList);

	/** The primitive's instances changed; UpdateInstanceGroups regroups them by slot. */
	void MarkInstancesDirty(int32 PrimitiveIndex);

	/** Groups the instances of primitives marked dirty (or resized) by slot. */
	void UpdateInstanceGroups(TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData);

	/** The slots the primitive's transform provider animates this frame, for primitives registered with bReportsActiveSlots. */
	void SetRequestedActiveSlots(int32 PrimitiveIndex, const FSkinningActiveSlotBits& Requested);

	// Per scene update, in call order

	/** Records a render's views (PreRender); scene updates use all views of the previous frame's renders for LODs and priorities. */
	void AddViewSnapshots(TConstArrayView<FViewSnapshot> Views);

	/**
	 * Starts a scene update and returns the number of LOD selection ranges. GetRasterLOD returns a primitive's LOD from the skeletal
	 * mesh updater; a slot set's slots never trace finer than the finest one among its primitives.
	 */
	int32 BeginSceneUpdate(FRHICommandListBase& RHICmdList, TFunctionRef<int32(int32 PrimitiveIndex)> GetRasterLOD);

	/**
	 * Computes the range's slot priorities and LOD radii from the instance bounds. Ranges may run concurrently between BeginSceneUpdate
	 * and UpdateForScene; each only writes its own slots.
	 */
	void SelectRayTracingLODs(int32 RangeIndex, TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData);

	/** Admits slots within the budget, applies slot changes, releases storage and selects this frame's initial builds. */
	void UpdateForScene(FRHICommandListBase& RHICmdList);

	// Consumption (render)

	/** The primitive's traced slots and instance grouping for its ray tracing instances. Also records the primitive's gather frame. */
	FSkinningRayTracingView GetRayTracingView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const;

	/** IRayTracingExternalGeometryUpdater: this frame's initial builds, and refit candidates of slots gathered this frame. */
	virtual void GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits) override;

	/** IRayTracingExternalGeometryUpdater: skins the builds and granted refits into their blocks before the BLAS updates. */
	virtual void AddDispatchPasses(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags ComputePassFlags,
		const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
		TConstArrayView<FRayTracingExternalUpdateRequest> Builds,
		TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefits,
		TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs) override;

private:
	using FSlotRef = UE::SkinningCache::FSlotRef;
	using FSlotRefArray = TArray<FSlotRef, SceneRenderingAllocator>;
	using FBuildSelectionInput = UE::SkinningCache::FBuildSelectionInput;
	using FSkinDispatch = UE::SkinningCache::FSkinDispatch;
	using FRayTracingCandidate = UE::SkinningCache::FRayTracingCandidate;
	using FRayTracingInitialBuilds = UE::SkinningCache::FRayTracingInitialBuilds;
	using FRayTracingLODTable = UE::SkinningCache::Private::FRayTracingLODTable;
	using FSlotLODState = UE::SkinningCache::Private::FSlotLODState;
	using FSlotSet = UE::SkinningCache::Private::FSlotSet;

	struct FPrimitive
	{
		const FSkeletalMeshObject* MeshObject = nullptr;

		// Sorted by slot; SlotOffsets has NumSlots + 2 offsets (one group per slot, the last group holding out of range slots).
		TArray<uint32> InstanceIndices;
		TArray<uint32> SlotOffsets;
		TArray<uint32> StaticPoseInstanceIndices;

		int32 SlotSetIndex = INDEX_NONE;
		uint32 RegisteredFrame = 0;
	};

	struct FPendingPrimitive
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		TOptional<FSkinningAssetBatchKey> BatchKey;
		uint32 NumSlots = 0;
		bool bReportsActiveSlots = false;
	};

	struct FBoundSkinDispatch
	{
		const FRayTracingLODTable* LODTable = nullptr;
		TRefCountPtr<FRHIUnorderedAccessView> OutputUAV;
		uint32 PrimitiveIndex = 0;
		uint32 SlotListOffset = 0;
		uint32 NumSlots = 0;
	};

	struct FRayTracingLODSelectionRange
	{
		int32 SlotSetIndex = INDEX_NONE;
		uint32 FirstSlot = 0;
		uint32 EndSlot = 0;
	};

	struct FRayTracingCandidateSlot
	{
		int32 SlotSetIndex = INDEX_NONE;
		uint32 Slot = 0;
	};

	struct FReportedStats
	{
		uint64 PageBytes = 0;
		uint64 BLASBytes = 0;
		uint64 AdmittedBytes = 0;
		int64 ActiveSlots = 0;
		int64 BuiltSlots = 0;
		int64 AdmittedSlots = 0;
		int64 OverBudgetSlots = 0;
		int64 FallbackInstances = 0;
		int64 PriorityViews = 0;
		int64 AdmittedSlotsByLOD[8] = {};
	};

	struct FRemovedLODTable
	{
		TUniquePtr<FRayTracingLODTable> LODTable;
		uint32 RemovedFrame = 0;
	};

	enum class ECreateResult : uint8
	{
		Created,
		NotReady,
		Unsupported
	};

	ECreateResult AddPrimitive(FRHICommandListBase& RHICmdList, int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots);
	void AddPrimitiveRecord(int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, int32 SlotSetIndex);
	FPrimitive* FindPrimitive(int32 PrimitiveIndex);
	const FPrimitive* FindPrimitive(int32 PrimitiveIndex) const;
	FPrimitive& GetPrimitive(int32 PrimitiveIndex);
	const FPrimitive& GetPrimitive(int32 PrimitiveIndex) const;
	TUniquePtr<FRayTracingLODTable> CreateLODTable(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, int32 LODIndex, ECreateResult& OutResult) const;
	int32 AddLODTable(TUniquePtr<FRayTracingLODTable> LODTable, int32 SlotSetIndex, uint32 NumSlots);
	void EnsureLODTables(FRHICommandListBase& RHICmdList, int32 SlotSetIndex);
	void RemoveSlotSet(int32 SlotSetIndex);
	void RemoveLODTable(int32 LODTableIndex);
	void ResizeSlotSet(int32 SlotSetIndex, uint32 NumSlots);
	void ResizeLODTable(int32 LODTableIndex, uint32 NumSlots);

	void GetBuildSelectionInputs(bool bWithGatherState, TArray<FBuildSelectionInput, SceneRenderingAllocator>& OutInputs) const;
	void ResetSlot(FRayTracingLODTable& LODTable, uint32 Slot);
	void UpdateFallbackInstances(FPrimitive& Primitive) const;
	void ReportStats(const FReportedStats& Stats);

#if !UE_BUILD_SHIPPING
	void Audit() const;
#endif

	FSkinningCachePagedStorage VertexPages;
	TSparseArray<TUniquePtr<FSlotSet>> SlotSets;
	TSparseArray<TUniquePtr<FRayTracingLODTable>> LODTables;
	TMap<FSkinningAssetBatchKey, int32> SlotSetIndices;

	// Views and passes of the removal frame can still reference these LOD tables' BLASes and blocks.
	TArray<FRemovedLODTable> RemovedLODTables;

	// Registered primitives; PrimitiveHandles maps a persistent primitive index to its element (INDEX_NONE when not registered).
	TSparseArray<FPrimitive> Primitives;
	TArray<int32> PrimitiveHandles;
	TMap<int32, FPendingPrimitive> PendingPrimitives;
	mutable TArray<uint32> LastGatheredFrames;

	TSet<int32> DirtyInstancePrimitives;
	TSet<int32> DirtyFallbackPrimitives;
	TSet<int32> DirtyRequestSlotSets;
	TSet<int32> DirtyTracedSlotSets;

	// Kept until the active slots match the requested ones, so allocation failures retry.
	TSet<int32> PendingSlotChangeLODTables;

	TUniquePtr<FRayTracingInitialBuilds> InitialBuilds;

	TArray<FViewSnapshot> PendingViewSnapshots;
	uint64 PendingViewSnapshotsFrame = MAX_uint64;
	TArray<FViewSnapshot> ViewSnapshots;
	uint64 ViewSnapshotsFrame = MAX_uint64;
	TArray<FRayTracingLODSelectionRange> LODSelectionRanges;

	FReportedStats CurrentStats;
	FReportedStats ReportedStats;

	uint64 TotalSlots = 0;
	uint64 TotalBuiltSlots = 0;
	uint64 TotalGeometryBytes = 0;
	float LODRadiusScale = 1.0f;
	uint32 NumRefitRequests = 0;
	uint32 LastReleaseFrame = MAX_uint32;
	bool bReportedAllocationFailure = false;
};

#endif // RHI_RAYTRACING
