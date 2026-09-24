// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

/**
 * Picks the ray tracing cache slots to skin and rebuild each frame within a triangle budget. Slots that were never built
 * are served first so new primitives leave the static fallback quickly; the remaining budget round-robins over built
 * slots, visiting each at most once per frame. Inactive entries are skipped. At least one slot is scheduled per call
 * when any work exists, so an oversized slot cannot starve.
 */
class FSkinningRayTracingScheduler
{
public:
	struct FEntry
	{
		uint32 NumSlots = 0;
		uint32 NumBuiltSlots = 0;
		uint32 NumTrianglesPerSlot = 0;
		bool bActive = false;
	};

	struct FWork
	{
		int32 EntryIndex = INDEX_NONE;
		uint32 FirstSlot = 0;
		uint32 NumSlots = 0;
		bool bInitialBuild = false;
	};

	/** A budget of zero is unlimited. An entry may receive an initial build range and an update range. */
	void Schedule(TConstArrayView<FEntry> Entries, uint32 TriangleBudget, TArray<FWork>& OutWork);

private:
	int32 CursorEntry = 0;
	uint32 CursorSlot = 0;
};

#if RHI_RAYTRACING

#include "RenderGraphDefinitions.h"
#include "SkinningSceneExtensionInterface.h"

class FRDGBuilder;
class FSkeletalMeshObject;
class FInstanceSceneDataBuffers;

/**
 * Skins the coarsest LOD of instanced skinned meshes once per transform slot (animation index) and keeps one BLAS per
 * slot, shared by every instance playing that slot. Primitives batched onto one transform allocation share an entry.
 * FSkinningSceneExtension forwards primitive lifetime events during scene updates and calls Render after the transform
 * providers ran. Only entries requested by the ray tracing gather in the previous or current frame are processed.
 *
 * Invariants: resources are only created during scene updates, and removed entries are handed to that scene update's
 * graph, so passes and the entry-owned parts of ray tracing views (slots, geometries, buffers) recorded in the graph stay
 * valid until it is destroyed. The instance grouping in a view is primitive-owned and only valid until the next scene
 * update. A slot is exposed only once its first build has been recorded ahead of the ray tracing scene build.
 */
class FSkinningRayTracingCache
{
public:
	FSkinningRayTracingCache();
	~FSkinningRayTracingCache();

	/**
	 * [Scene update] Registers the primitive or re-creates its entry when the slot count changes. NumSlots of zero
	 * unregisters it. Primitives passing the same BatchKey share one entry.
	 */
	void UpdatePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey);

	/** [Scene update] Unregisters the primitive. */
	void RemovePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex);

	/** [Scene update] Retries primitives whose render resources were not yet initialized when they were registered. */
	void UpdatePendingPrimitives(FRHICommandListBase& RHICmdList);

	/** [Scene update] Flags a registered primitive whose instance data changed, so its instances are regrouped by slot. */
	void MarkInstancesDirty(int32 PrimitiveIndex);

	/** [Scene update] Regroups the instances of newly registered and dirty primitives by transform slot. */
	void UpdateInstanceGroups(TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData);

	/** [Renderer] Skins and builds this frame's scheduled slots. Only the first call per frame does work. */
	void Render(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef SkinningHeaders, FRDGBufferSRVRef BoneTransforms);

	/** [Ray tracing gather] Also marks the primitive's entry as requested for this frame. */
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
	};

	struct FPendingPrimitive
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		uint32 NumSlots = 0;
		TOptional<FSkinningAssetBatchKey> BatchKey;
	};

	enum class ECreateResult : uint8
	{
		Created,
		NotReady,
		Unsupported
	};

	ECreateResult AddPrimitive(FRHICommandListBase& RHICmdList, int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey);
	TUniquePtr<FEntry> CreateEntry(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, ECreateResult& OutResult) const;
	void RemoveEntry(FRDGBuilder& GraphBuilder, int32 EntryIndex);

	TSparseArray<TUniquePtr<FEntry>> Entries;
	TArray<FSkinningRayTracingScheduler::FEntry> ScheduleEntries;
	TMap<int32, FPrimitive> Primitives;
	TMap<FSkinningAssetBatchKey, int32> BatchEntries;
	TMap<int32, FPendingPrimitive> PendingPrimitives;
	TSet<int32> DirtyInstancePrimitives;
	FSkinningRayTracingScheduler Scheduler;
	uint32 LastRenderFrame = MAX_uint32;
};

#endif // RHI_RAYTRACING
