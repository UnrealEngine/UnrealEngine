// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
struct FRayTracingCullingParameters;

/**
 * Runs the skinning cache in the frame. Every scene update removes primitives and invalidates descriptors; the scene update of each render
 * with views launches tasks in that render's graph (LaunchPlan): registration, instance LOD selection and the LOD range write relevance
 * reads once the headers are allocated, then the plan.
 * The frame's first scene update commits and dispatches the plan, and the ray tracing gather waits for it (UE::SkinningCache::GetPlanTask).
 * Owns the cache and the state that lives across scene updates; an update's own data lives in its graph.
 */
class FSkinningCacheScheduler
{
public:
	using FDescribePrimitive = TFunction<TOptional<UE::SkinningCache::FPrimitiveDesc>(int32 ScenePrimitiveId)>;
	using FGetSingleMeshPose = TFunction<UE::SkinningCache::FSingleMeshPose(int32 ScenePrimitiveId)>;
	using FQueryActiveSlots = TFunction<bool(int32 ScenePrimitiveId, TBitArray<SceneRenderingBitArrayAllocator>& OutActiveSlots)>;

	FSkinningCacheScheduler(FScene& InScene, FDescribePrimitive InDescribePrimitive, FGetSingleMeshPose InGetSingleMeshPose, FQueryActiveSlots InQueryActiveSlots);
	~FSkinningCacheScheduler();

	const FSkinningCache& GetCache() const
	{
		return *Cache;
	}

	FSkinningCache& GetCache()
	{
		return *Cache;
	}

	/** Returns the primitive's dynamic mesh bounds index. */
	int32 AddPrimitive(int32 ScenePrimitiveId, const FSkeletalMeshObject* MeshObject, UE::SkinningCache::EMeshKind MeshKind, UE::SkinningCache::ERayTracingCullingFlags RayTracingCullingFlags, bool bStartsDemotable);

	void RemovePrimitives(TConstArrayView<SceneData::FPrimitiveId> RemovedPrimitiveIds);

	/** The raster mode switches the last plan decided, for primitives still registered with the same mesh object. */
	TArray<FSkinningCache::FVertexFactoryChange> TakeVertexFactoryChanges();

	/** The primitive's descriptor is read again before the next plan (from the header allocation task, which sees every primitive). */
	void InvalidatePrimitive(int32 ScenePrimitiveId);

	/** The primitive's instances changed (count or slots): the next plan reads them again. */
	void InvalidateInstances(int32 ScenePrimitiveId);

	/**
	 * Launches registration, instance LOD selection for Views and the LOD range write in this graph, once HeadersReady completed, then the
	 * plan once the selection and the deformation input gather completed.
	 * The poses of single meshes (read once HeadersReady completed) set their LODs; the plan reads the active slots.
	 * Single meshes that every ray traced view's culling (RayTracingCullingViews) culls are not ray traced; without such views all are.
	 */
	void LaunchPlan(
		FRDGBuilder& GraphBuilder,
		UE::SkinningCache::Views::FViewSnapshots Views,
		TConstArrayView<FRayTracingCullingParameters> RayTracingCullingViews,
		const UE::Tasks::FTask& HeadersReady,
		const FSkinningDeformationInputs* DeformationInputs,
		bool bRunAsync);

	/** A plan was launched in this graph and its entries are not dispatched yet. */
	bool IsDispatchPending(FRDGBuilder& GraphBuilder) const;

	/** Joins this graph's plan, once: storage growth, instance state upload and validation. True when this call committed it. */
	bool CommitPlan(FRDGBuilder& GraphBuilder);

	/** Completes this graph's UE::SkinningCache::GetRasterModeTask once InlineSwitchTask completes; call once the plan commits or can't. */
	void CompleteRasterModeTask(FRDGBuilder& GraphBuilder, const UE::Tasks::FTask& InlineSwitchTask);

	/** Builds the adjacencies the selection created and skins the entries of this graph's plan, once. */
	void Dispatch(FRDGBuilder& GraphBuilder, const UE::SkinningCache::FSceneInputs& SceneInputs);

	/** Every render: the instance states cover every GPU scene instance id. */
	void ReserveInstanceStates(FRDGBuilder& GraphBuilder);

	/** End of a render: reads the render's instance visibility back for later plans. */
	void CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder);

	/** The last plan's raster mode switch, after which the primitives it turned away draw inline; empty when that plan could not turn primitives away. */
	const UE::Tasks::FTask& GetRasterModeTask() const
	{
		return RasterModeTask;
	}

	/** By scene primitive id: the LODs each primitive's instances use (InstanceLODOverrides). */
	const FScenePrimitiveData::TDataArrayDirect<UE::InstanceLODOverrides::FRange>& GetInstanceLODRanges() const
	{
		return InstanceLODRanges;
	}

private:
	FScene& Scene;
	FDescribePrimitive DescribePrimitive;
	FGetSingleMeshPose GetSingleMeshPose;
	FQueryActiveSlots QueryActiveSlots;
	TSharedRef<FSkinningDynamicMeshBounds> DynamicMeshBounds;
	TSharedRef<FSkinningCache> Cache;
	UE::SkinningCache::RecomputeTangents::FAdjacencyRegistry Adjacencies;
	TBitArray<> InvalidatedPrimitives;
	TBitArray<> Primitives;
	TArray<UE::SkinningCache::ERayTracingCullingFlags> PrimitiveRayTracingCullingFlags;
	FScenePrimitiveData::TDataArrayDirect<UE::InstanceLODOverrides::FRange> InstanceLODRanges;
	TArray<int32> InstanceLODRangePrimitives;
	UE::Tasks::FTask RasterModeTask;
	uint64 LastPlanFrame = 0;
	uint32 LastProviderSerial = 0;
	bool bAreAllPrimitivesInvalidated = false;
};