// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneView.h"
#include "ShaderPrintParameters.h"
#include "SceneTextureParameters.h"
#include "Substrate/Substrate.h"
#include "SceneUniformBuffer.h"
#include "Lumen/LumenHardwareRayTracingCommon.h"
#include "LumenRefViewState.h"
#include "VolumetricCloudRendering.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLumenRefParameters, )
	SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
	SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintUniformBuffer)
	SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureParameters, SceneTextures)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTexturesStruct)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, RandomSequenceSpaceFillingCurve)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FReflectionUniformParameters, ReflectionStruct)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FForwardLightUniformParameters, ForwardLightStruct)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(LightFunctionAtlas::FLightFunctionAtlasGlobalParameters, LightFunctionAtlas)
	SHADER_PARAMETER_STRUCT_INCLUDE(FLightCloudTransmittanceParameters, CloudShadow)
	SHADER_PARAMETER(int32, bCloudShadowEnabled)
	SHADER_PARAMETER(int32, bDirectionalLightPerPixelTransmittanceEnabled)
	SHADER_PARAMETER(int32, SelectedForwardDirectionalLightIndex)
	SHADER_PARAMETER(uint32, LumenRefScreenTraces)
	SHADER_PARAMETER(uint32, LumenRefFrameIndex)
	SHADER_PARAMETER(uint32, LumenRefMaxBounces)
	SHADER_PARAMETER(float, LumenRefMaxTraceDistance)
	SHADER_PARAMETER(float, MaxRayIntensity)
	SHADER_PARAMETER(uint32, MaxLocalLightCandidateSamples)
	SHADER_PARAMETER(float, LumenRefCachedLightingPreExposure)
	SHADER_PARAMETER(float, LumenRefOneOverCachedLightingPreExposure)
	SHADER_PARAMETER(FVector3f, LumenRefLightingQuantizationError)
	SHADER_PARAMETER(int32, DebugMode)
	SHADER_PARAMETER(FIntPoint, DebugCursorPosition)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FLumenRefRayTracingParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(RaytracingAccelerationStructure, TLAS)
	SHADER_PARAMETER_RDG_BUFFER_SRV(RaytracingAccelerationStructure, FarFieldTLAS)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, RayTracingSceneMetadata)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWInstanceHitCountBuffer)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<Lumen::FHitGroupRootConstants>, HitGroupData)
	SHADER_PARAMETER_STRUCT_REF(FLumenHardwareRayTracingUniformBufferParameters, LumenHardwareRayTracingUniformBuffer)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FNaniteRayTracingUniformParameters, NaniteRayTracing)
	SHADER_PARAMETER(FVector2f, GBufferRayBias)
	SHADER_PARAMETER(FVector2f, RayHitRayBias)
	SHADER_PARAMETER(float, LightEndBias)
END_SHADER_PARAMETER_STRUCT()

// No resources here in order not to bind SRV and UAV of the same resource
BEGIN_SHADER_PARAMETER_STRUCT(FLumenRefWorldCacheParameters, )
	SHADER_PARAMETER(uint32, WorldCacheMaxEntries)
	SHADER_PARAMETER(uint32, WorldCacheDebugMaxEntries)
	SHADER_PARAMETER(FVector3f, WorldCacheDebugOriginOffset)
	SHADER_PARAMETER(float, OneOverWorldCacheCellSizeScale)
	SHADER_PARAMETER(uint32, bLumenRefWorldCacheMark)
END_SHADER_PARAMETER_STRUCT()

class FLumenRefViewContext
{
public:
	FLumenRefParameters LumenRefParameters;
	FLumenRefWorldCacheParameters LumenRefWorldCacheParameters;

	FRDGBufferRef WorldCacheHashTable = nullptr;
	FRDGBufferRef WorldCacheHeader = nullptr;
	FRDGBufferRef WorldCacheData = nullptr;
	FRDGBufferRef WorldCacheMaterial = nullptr;
	FRDGBufferRef WorldCacheLighting = nullptr;
	FRDGBufferRef WorldCacheDebugData = nullptr;
	EPixelFormat WorldCacheLightingFormat = PF_Unknown;
};

// Temporaries valid only in a single frame
class FLumenRefFrameTemporaries
{
public:
	TArray<FLumenRefViewContext, SceneRenderingAllocator> ViewContexts;
};

namespace LumenRef
{
	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform);
	void ModifyCompilationEnvironment(EShaderPlatform Platform, FShaderCompilerEnvironment& OutEnvironment);
	void SetRayTracingParameters(FRDGBuilder& GraphBuilder, const FViewInfo& View, FLumenRefRayTracingParameters& RayTracingParameters);
	bool IsDebugEnabled();
	EPixelFormat GetLightingDataFormat();
};
