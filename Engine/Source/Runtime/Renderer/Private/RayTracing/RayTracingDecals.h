// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"
#include "RenderGraphDefinitions.h"
#include "SceneUniformBuffer.h"

/** Resolving the decal records into their own buffer has been measured as faster than reading from GPUScene in the callable shaders. */
BEGIN_SHADER_PARAMETER_STRUCT(FPathTracingDecalSceneParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, Records)
END_SHADER_PARAMETER_STRUCT()

// Declared on every platform: the scene uniform buffer layout must not depend on RHI_RAYTRACING, shaders are compiled by a build that has it.
DECLARE_SCENE_UB_STRUCT(FPathTracingDecalSceneParameters, PathTracingDecals, )

#if RHI_RAYTRACING

class FScene;
class FSceneView;
class FViewInfo;
class FShaderType;
class FRHIRayTracingShader;
class FGlobalShaderMap;
class FMaterial;
class FMaterialRenderProxy;

enum EBlendMode : int;

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FRayTracingDecals, RENDERER_API)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D<uint>, Grid)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, GridData)
	SHADER_PARAMETER(uint32, GridResolution)
	SHADER_PARAMETER(uint32, GridMaxCount)
	SHADER_PARAMETER(uint32, GridNumClipmaps)
	SHADER_PARAMETER(float , GridExtents)
	SHADER_PARAMETER(uint32, Count)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, Calls)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

/**
 * The path tracer's projected decals, built from the decal scene extension: one entry per decal instance in the decal
 * sort order, and one callable shader slot per decal material. The decals themselves are read from GPUScene.
 */
struct FRayTracingDecalList
{
	struct FMaterialSlot
	{
		FMaterialRenderProxy const* MaterialProxy = nullptr;
		FMaterial const* Material = nullptr;
	};

	/** One per callable shader slot. */
	TArray<FMaterialSlot> Materials;

	/** x: GPUScene instance ID of the decal, y: index into Materials. */
	TArray<FUintVector2> Decals;
};

/**
 * Gathers the decals shown in InView (all decals when null) from the decal scene extension. Decals whose material has no
 * callable shader are dropped when bInRequireCallableShader is set. Render thread.
 */
void GatherRayTracingDecals(FScene const& InScene, FSceneView const* InView, const ERHIFeatureLevel::Type InFeatureLevel, const bool bInRequireCallableShader, FRayTracingDecalList& OutList);

TRDGUniformBufferRef<FRayTracingDecals> CreateNullRayTracingDecalsUniformBuffer(FRDGBuilder& GraphBuilder);

/** Adds one callable shader command per decal material at BaseCallableSlotIndex, OutNumCallableSlots is their number. */
TRDGUniformBufferRef<FRayTracingDecals> CreateRayTracingDecalData(FRDGBuilder& GraphBuilder, FScene& Scene, const FViewInfo& View, uint32 BaseCallableSlotIndex, uint32& OutNumCallableSlots);

/**
 * Fills the decal grid of View.RayTracingDecalUniformBuffer and the view's decal records from GPUScene, and publishes
 * the records in the scene uniform buffer for the lifetime of the scope.
 * Create when the path tracer renders the view, after the frame's GPUScene uploads and compute instance writes, and
 * keep it alive until the last path tracing pass of the view.
 */
class FScopedRayTracingDecals
{
public:
	FScopedRayTracingDecals(FRDGBuilder& InGraphBuilder, FViewInfo const& InView);
	~FScopedRayTracingDecals();

	UE_NONCOPYABLE(FScopedRayTracingDecals);

private:
	FRDGBuilder& GraphBuilder;
	FViewInfo const& View;
	bool bPublishedRecords = false;
};

FShaderType* GetRayTracingDecalMaterialShaderType(EBlendMode BlendMode);

FRHIRayTracingShader* GetDefaultOpaqueMeshDecalHitShader(const FGlobalShaderMap* ShaderMap);
FRHIRayTracingShader* GetDefaultHiddenMeshDecalHitShader(const FGlobalShaderMap* ShaderMap);

#endif
