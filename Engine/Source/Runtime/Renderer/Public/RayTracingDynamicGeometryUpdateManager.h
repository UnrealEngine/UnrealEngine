// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIDefinitions.h"

#if RHI_RAYTRACING

#include "Containers/Set.h"
#include "Misc/Optional.h"
#include "RayTracingGeometryManagerTypes.h"
#include "RHI.h"
#include "RHIUtilities.h"
#include "RenderGraphDefinitions.h"
#include "SceneRenderingAllocator.h"
#include "MeshPassProcessor.h"
#include "SceneManagement.h"
#include "ScenePrimitiveId.h"

class FPrimitiveSceneProxy;
class FScene;
class FSceneView;
class FViewInfo;
class FRDGBuilder;
class FRayTracingGeometry;
struct FMeshComputeDispatchCommand;

DECLARE_UNIFORM_BUFFER_STRUCT(FSceneUniformParameters, RENDERER_API)

struct FRayTracingExternalUpdateRequest
{
	FRayTracingGeometry* Geometry = nullptr;

	/** When set, every segment of the build or refit reads its vertices at this byte offset; the geometry's initializer is unchanged. */
	TOptional<uint32> VertexBufferOffset;

	float Priority = 0.0f;

	/** Granted even when the budget is exhausted; it still counts toward the budget. */
	bool bIgnoresBudget = false;

	uint64 UserData = 0;
};

/** Shares the dynamic geometry budget, ranking and build pass for BLASes it owns. A skipped refit must leave the previous BLAS valid. */
class IRayTracingExternalGeometryUpdater
{
public:
	virtual ~IRayTracingExternalGeometryUpdater() = default;

	/**
	 * Render thread. The primitives relevant to the dynamic ray tracing instances of the current render, by scene primitive id.
	 * A primitive appears once per view and may produce no instances. The view is only valid during the call.
	 */
	virtual void SetGatheredPrimitives(TConstArrayView<SceneData::FPrimitiveId> GatheredPrimitives) {}

	/** Render thread, from ScheduleUpdates. Builds are never skipped or budgeted; refits are budgeted with the manager's own. */
	virtual void GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits) = 0;

	/** Adds the passes writing the builds' and granted refits' vertices and returns those buffers. The views are only valid during the call. */
	virtual void AddDispatchPasses(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags ComputePassFlags,
		const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
		TConstArrayView<FRayTracingExternalUpdateRequest> Builds,
		TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefits,
		TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs) = 0;
};

class FRayTracingDynamicGeometryUpdateManager
{
public:

	RENDERER_API FRayTracingDynamicGeometryUpdateManager();
	virtual RENDERER_API ~FRayTracingDynamicGeometryUpdateManager();
	
	/** Add dynamic geometry to update including CS shader to deform the vertices */
	RENDERER_API void AddDynamicGeometryToUpdate(
		FRHICommandListBase& RHICmdList,
		const FScene* Scene,
		const FSceneView* View,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		FRayTracingDynamicGeometryUpdateParams Params,
		uint32 PrimitiveId
	);

	/** Starts an update batch and returns the current shared buffer generation ID which is used for validation. */
	RENDERER_API int64 BeginUpdate();

	/**
	 * VisibleGeometries: when not null, updates of geometries missing from the set are skipped (ray tracing feedback). Builds are never skipped.
	 * bRecordDebugUpdateOutcomes: record why each skipped request was skipped, for FindDebugUpdateOutcome.
	 */
	RENDERER_API void ScheduleUpdates(FRDGBuilder& GraphBuilder, const TSet<RayTracing::FGeometryHandle>* VisibleGeometries, bool bRecordDebugUpdateOutcomes = false);

	enum class EDebugUpdateOutcome : uint8
	{
		SkippedByFeedback,	// Not in the tracing feedback set.
		SkippedByBudget,	// The update budget ran out first.
	};

	/**
	 * Why the last ScheduleUpdates skipped the geometry's request, or null when it had none, wasn't skipped, or outcomes weren't recorded.
	 * Valid from ScheduleUpdates until the next one, so tasks launched after it can read it.
	 */
	const EDebugUpdateOutcome* FindDebugUpdateOutcome(const FRayTracingGeometry* Geometry) const
	{
		return DebugUpdateOutcomes.Find(Geometry);
	}

	/** Add RDG pass which will dispatch all dynamic geometry vertex updates and then request BLAS build and update for all pending requests */
	RENDERER_API void AddDynamicGeometryUpdatePass(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags ComputePassFlags,
		const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUB,
		ERHIPipeline ResourceAccessPipelines,
		FRDGBufferRef& OutDynamicGeometryScratchBuffer);

	/** Clears the working arrays. External updaters stay pinned until EndUpdate. */
	RENDERER_API void Clear();

	/** Render thread. Held by weak reference. */
	RENDERER_API void RegisterExternalUpdater(const TSharedRef<IRayTracingExternalGeometryUpdater>& Updater);

	bool HasExternalUpdaters() const
	{
		return !ExternalUpdaters.IsEmpty();
	}

	void SetGatheredPrimitives(TConstArrayView<SceneData::FPrimitiveId> GatheredPrimitives)
	{
		for (const FExternalUpdater& External : ExternalUpdaters)
		{
			if (const TSharedPtr<IRayTracingExternalGeometryUpdater> Updater = External.Updater.Pin())
			{
				Updater->SetGatheredPrimitives(GatheredPrimitives);
			}
		}
	}

private:

	struct FExternalUpdater
	{
		TWeakPtr<IRayTracingExternalGeometryUpdater> Updater;

		// Set while the updater has requests, until EndUpdate.
		TSharedPtr<IRayTracingExternalGeometryUpdater> PinnedUpdater;
		TArray<FRayTracingExternalUpdateRequest> Builds;
		TArray<FRayTracingExternalUpdateRequest> Refits;
		TArray<FRayTracingExternalUpdateRequest> GrantedRefits;
		TArray<EAccelerationStructureBuildMode> GrantedRefitModes;
	};

	void GatherExternalRequests();
	bool HasExternalRequests() const;

	struct FUpdateRequest
	{
		const FScene* Scene = nullptr;
		const FSceneView* View = nullptr;
		const FPrimitiveSceneProxy* PrimitiveSceneProxy = nullptr;
		FRayTracingDynamicGeometryUpdateParams UpdateParams;
		uint32 PrimitiveId = UINT32_MAX;
		float Priority = 0.0f;
		bool bRecreateGeometry = false;
		bool bSkipped = false;
		EAccelerationStructureBuildMode ScheduledBuildMode = EAccelerationStructureBuildMode::Build;
	};

	static void DispatchUpdates(FRHICommandList& RHICmdList, TArrayView<FMeshComputeDispatchCommand> DispatchCommands, ERHIPipeline SrcResourceAccessPipelines = ERHIPipeline::Graphics, ERHIPipeline DstResourceAccessPipelines = ERHIPipeline::Graphics);

	void EndUpdate();

	void ClassifyRequests(const TSet<RayTracing::FGeometryHandle>* VisibleGeometries, bool bVertexBufferRequired);
	void AddRequestsToBuildList(FRDGBuilder& GraphBuilder);

	void AddDispatchCommands(
		FRHICommandListBase& RHICmdList,
		const FScene* Scene,
		const FSceneView* View,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		const FRayTracingDynamicGeometryUpdateParams& Params,
		uint32 PrimitiveId,
		FRWBuffer* RWBuffer,
		uint32 VertexBufferOffset,
		TArray<FMeshComputeDispatchCommand, SceneRenderingAllocator>& OutDispatchCommands);

	FRWBuffer* AllocateSharedBuffer(FRHICommandListBase& RHICmdList, uint32 VertexBufferSize, uint32& OutVertexBufferOffset);

	TArray<FUpdateRequest> BuildRequests;
	TArray<FUpdateRequest> UpdateRequests;

	// Group dispatch commands per view uniform buffer since it is specified when creating the RDG passes
	TMap<FRHIUniformBuffer*, TArray<FMeshComputeDispatchCommand, SceneRenderingAllocator>*> DispatchCommandsPerView;
	TMap<FRHIUniformBuffer*, FRHIUniformBuffer*> InstancedViewUniformBuffers;
	TArray<FRayTracingGeometryBuildParams, SceneRenderingAllocator>* BuildParams = nullptr;
	TArray<uint64, SceneRenderingAllocator>* BuildScratchSizes = nullptr; // One entry per BuildParams entry

	struct FSharedBuffer
	{
		FRWBuffer RWBuffer;
		uint32 UsedSize = 0;
		uint32 LastUsedGenerationID = 0;
		bool bPinned = false;
	};

	FSharedBuffer* FindVertexPositionBuffer(FRHIBuffer* Buffer) const;
	bool PinSharedBuffer(FRayTracingGeometry& Geometry);

	TArray<FSharedBuffer*> VertexPositionBuffers;

	// Any uniform buffers that must be kept alive until EndUpdate (after DispatchUpdates is called)
	TSet<FUniformBufferRHIRef> ReferencedUniformBuffers;

	// Generation ID when the shared vertex buffers have been reset. The current generation ID is stored in the FRayTracingGeometry to keep track
	// if the vertex buffer data is still valid for that frame - validated before generation the TLAS
	int64 SharedBufferGenerationID = 0;

	uint64 ScratchBufferSize = 0;

	TArray<FExternalUpdater> ExternalUpdaters;

	// Filled by ClassifyRequests when bRecordDebugUpdateOutcomes, and reset by every ScheduleUpdates.
	TMap<const FRayTracingGeometry*, EDebugUpdateOutcome> DebugUpdateOutcomes;
	bool bRecordDebugUpdateOutcomes = false;
};

#endif // RHI_RAYTRACING