// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIDefinitions.h"

#if RHI_RAYTRACING

#include "RHI.h"
#include "RHIUtilities.h"
#include "RenderGraphDefinitions.h"
#include "RayTracingDynamicGeometryUpdateManagerInterface.h"
#include "MeshPassProcessor.h"

class FPrimitiveSceneProxy;
class FScene;
class FSceneView;
class FViewInfo;
class FRDGBuilder;
class FRayTracingGeometry;
struct FRayTracingDynamicGeometryUpdateParams;

struct FMeshComputeDispatchCommand
{
	FMeshDrawShaderBindings ShaderBindings;
	TShaderRef<class FRayTracingDynamicGeometryConverterCS> MaterialShader;

	uint32 NumMaxVertices;
	uint32 NumCPUVertices;
	FRWBuffer* TargetBuffer;
};

class FRayTracingDynamicGeometryUpdateManager : public IRayTracingDynamicGeometryUpdateManager
{
public:

	RENDERER_API FRayTracingDynamicGeometryUpdateManager();
	virtual RENDERER_API ~FRayTracingDynamicGeometryUpdateManager();
	
	/** Add a pending update */
	RENDERER_API virtual void AddGeometryToUpdate(FRayTracingGeometry* RayTracingGeometry) override;

	/** Remove a pending update. */
	RENDERER_API virtual void RemoveGeometryToUpdate(FRayTracingGeometry* RayTracingGeometry) override;
	
	/** Add dynamic geometry to update including CS shader to deform the vertices */
	RENDERER_API void AddDynamicGeometryToUpdate(
		FRHICommandListBase& RHICmdList,
		const FScene* Scene, 
		const FSceneView* View, 
		const FPrimitiveSceneProxy* PrimitiveSceneProxy, 
		const FRayTracingDynamicGeometryUpdateParams& Params,
		uint32 PrimitiveId 
	);

	/** Starts an update batch and returns the current shared buffer generation ID which is used for validation. */
	RENDERER_API int64 BeginUpdate();

	/** Add RDG pass which will dispatch all dynamic geometry vertex updates and then request BLAS build and update for all pending requests */
	RENDERER_API void AddDynamicGeometryUpdatePass(const FViewInfo& View, FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags, ERHIPipeline ResourceAccessPipelines, FRDGBufferRef& OutDynamicGeometryScratchBuffer);

	/** Clears the working arrays to not hold any references. */
	RENDERER_API void Clear();

	UE_DEPRECATED(5.5, "Use AddDynamicGeometryUpdatePass instead.")
	RENDERER_API void DispatchUpdates(FRHICommandList& RHICmdList, FRHIBuffer* ScratchBuffer, ERHIPipeline SrcResourceAccessPipelines = ERHIPipeline::Graphics, ERHIPipeline DstResourceAccessPipelines = ERHIPipeline::Graphics);

	UE_DEPRECATED(5.5, "Use AddDynamicGeometryUpdatePass instead.")
	RENDERER_API void EndUpdate();

	UE_DEPRECATED(5.5, "Use AddDynamicGeometryUpdatePass instead which allocates scratch buffer internally.")
	RENDERER_API uint32 ComputeScratchBufferSize();

private:

	// Prepares DispatchCommands and BuildParams and returns the number of bytes needed for scratch buffer
	uint32 Update();

	FCriticalSection RTGeometriesToUpdateCS;
	TMap<FRayTracingGeometry*, EAccelerationStructureBuildMode> RTGeometriesToUpdate;

	struct FRayTracingDynamicGeometryBuildParams
	{
		TArray<FMeshComputeDispatchCommand> DispatchCommands;
		FRayTracingGeometry* Geometry;
		int32 SegmentOffset = -1;
	};

	TArray<FRayTracingDynamicGeometryBuildParams> DynamicGeometryBuilds;
	TArray<FRayTracingDynamicGeometryBuildParams> DynamicGeometryUpdates;

	TArray<FMeshComputeDispatchCommand> DispatchCommands;
	TArray<FRayTracingGeometryBuildParams> BuildParams;
	TArray<FRayTracingGeometrySegment> Segments;

	struct FVertexPositionBuffer
	{
		FRWBuffer RWBuffer;
		uint32 UsedSize = 0;
		uint32 LastUsedGenerationID = 0;
	};
	TArray<FVertexPositionBuffer*> VertexPositionBuffers;

	// Any uniform buffers that must be kept alive until EndUpdate (after DispatchUpdates is called)
	TArray<FUniformBufferRHIRef> ReferencedUniformBuffers;

	// Generation ID when the shared vertex buffers have been reset. The current generation ID is stored in the FRayTracingGeometry to keep track
	// if the vertex buffer data is still valid for that frame - validated before generation the TLAS
	int64 SharedBufferGenerationID = 0;
};

UE_DEPRECATED(5.6, "Use FRayTracingDynamicGeometryUpdateManager instead of FRayTracingDynamicGeometryCollection");
class FRayTracingDynamicGeometryCollection : public FRayTracingDynamicGeometryUpdateManager
{
};

#endif // RHI_RAYTRACING