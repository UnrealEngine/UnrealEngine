// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"
#include "RenderGraphDefinitions.h"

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
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, Records)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FRayTracingDecalRecords, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, Records)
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
 * Fills the decal grid and the decal records of View.RayTracingDecalUniformBuffer from GPUScene. Call when the path tracer
 * renders the view, after the frame's GPUScene uploads and compute instance writes (CreateRayTracingDecalData runs before them).
 */
void AddRayTracingDecalPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View);

FShaderType* GetRayTracingDecalMaterialShaderType(EBlendMode BlendMode);

FRHIRayTracingShader* GetDefaultOpaqueMeshDecalHitShader(const FGlobalShaderMap* ShaderMap);
FRHIRayTracingShader* GetDefaultHiddenMeshDecalHitShader(const FGlobalShaderMap* ShaderMap);

#endif
