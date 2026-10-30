// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InstanceCulling/InstanceLODOverrides.h"
#include "RenderGraphDefinitions.h"
#include "SceneRenderingAllocator.h"
#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "Tasks/Task.h"

class FRDGBuilder;
class FScene;
class FSkinningDeformationInputs;

/**
 * Runs the skinning cache in the frame. Every scene update removes primitives and invalidates descriptors; the scene update of each render
 * with views launches tasks in that render's graph: registration, instance LOD selection and the LOD range write relevance reads once the
 * headers are allocated (LaunchSelection), then the plan once the transform providers wrote their active slots (LaunchPlan).
 * The frame's first scene update commits and dispatches the plan, and the ray tracing gather waits for it (UE::SkinningCache::GetPlanTask).
 * Owns the cache and the state that lives across scene updates; an update's own data lives in its graph.
 */
class FSkinningCacheScheduler
{
public:
	using FDescribePrimitive = TFunction<TOptional<UE::SkinningCache::FPrimitiveDesc>(int32 ScenePrimitiveId)>;
	using FGetSingleMeshPose = TFunction<UE::SkinningCache::FSingleMeshPose(int32 ScenePrimitiveId)>;

	FSkinningCacheScheduler(FScene& InScene, FDescribePrimitive InDescribePrimitive, FGetSingleMeshPose InGetSingleMeshPose);
	~FSkinningCacheScheduler();

	const FSkinningCache& GetCache() const
	{
		return *Cache;
	}

	FSkinningCache& GetCache()
	{
		return *Cache;
	}

	void RemovePrimitives(TConstArrayView<SceneData::FPrimitiveId> RemovedPrimitiveIds);

	/** The raster mode switches the last plan decided, for primitives still registered with the same mesh object. */
	TArray<FSkinningCache::FVertexFactoryChange> TakeVertexFactoryChanges();

	/** The primitive's descriptor is read again before the next plan (from the header allocation task, which sees every primitive). */
	void InvalidatePrimitive(int32 ScenePrimitiveId);

	/** The primitive's instances changed (count or slots): the next plan reads them again. */
	void InvalidateInstances(int32 ScenePrimitiveId);

	/**
	 * Launches registration, instance LOD selection for Views and the LOD range write in this graph, once HeadersReady completed.
	 * The poses of single meshes (read once HeadersReady completed) set their LODs and which of them skin.
	 */
	void LaunchSelection(FRDGBuilder& GraphBuilder, UE::SkinningCache::Views::FViewSnapshots Views, const UE::Tasks::FTask& HeadersReady, bool bRunAsync);

	/** A selection was launched in this graph (its transform providers write active slots for the plan). */
	bool IsUpdating(FRDGBuilder& GraphBuilder) const;

	/** A selection was launched in this graph and its entries are not dispatched yet. */
	bool IsDispatchPending(FRDGBuilder& GraphBuilder) const;

	/** The bits a transform provider sets for the slots it animates (only while IsUpdating). */
	TBitArray<SceneRenderingBitArrayAllocator>* AllocateActiveSlots(FRDGBuilder& GraphBuilder, int32 ScenePrimitiveId, uint32 NumSlots);

	/** Launches the plan after the selection, once the transform providers wrote their active slots (no-op without a selection). */
	void LaunchPlan(FRDGBuilder& GraphBuilder, const FSkinningDeformationInputs* DeformationInputs);

	/** Joins this graph's plan, once: storage growth, instance state upload and validation. True when this call committed it. */
	bool CommitPlan(FRDGBuilder& GraphBuilder);

	/** Builds the adjacencies the selection created and skins the entries of this graph's plan, once. */
	void Dispatch(FRDGBuilder& GraphBuilder, const UE::SkinningCache::FSceneInputs& SceneInputs);

	/** Every render: the instance states cover every GPU scene instance id. */
	void ReserveInstanceStates(FRDGBuilder& GraphBuilder);

	/** End of a render: reads the render's instance visibility back for later plans. */
	void CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder);

	/** By scene primitive id: the LODs each primitive's instances use (InstanceLODOverrides). */
	const FScenePrimitiveData::TDataArrayDirect<UE::InstanceLODOverrides::FRange>& GetInstanceLODRanges() const
	{
		return InstanceLODRanges;
	}

private:
	FScene& Scene;
	FDescribePrimitive DescribePrimitive;
	FGetSingleMeshPose GetSingleMeshPose;
	TSharedRef<FSkinningDynamicMeshBounds> DynamicMeshBounds;
	// Shared so the ray tracing dynamic geometry manager can hold a weak reference.
	TSharedRef<FSkinningCache> Cache;
	UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry Adjacencies;
	/** Described again by the next plan. */
	TBitArray<> InvalidatedPrimitives;
	TBitArray<> KnownPrimitives;
	FScenePrimitiveData::TDataArrayDirect<UE::InstanceLODOverrides::FRange> InstanceLODRanges;
	/** The primitives with a range in InstanceLODRanges. */
	TArray<int32> InstanceLODRangePrimitives;
	uint64 LastPlanFrame = 0;
	uint32 LastProviderSerial = 0;
	bool bAreAllPrimitivesInvalidated = false;
};
