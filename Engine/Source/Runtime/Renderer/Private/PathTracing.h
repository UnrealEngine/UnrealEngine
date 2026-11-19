// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PathTracingResources.h"
#include "ShaderParameterMacros.h"
#include "PathTracingOutputInvalidateReason.h"

// this struct holds skylight parameters
BEGIN_SHADER_PARAMETER_STRUCT(FPathTracingSkylight, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SkylightTexture)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SkylightPdf)
	SHADER_PARAMETER_SAMPLER(SamplerState, SkylightTextureSampler)
	SHADER_PARAMETER(float, SkylightInvResolution)
	SHADER_PARAMETER(int32, SkylightMipCount)
END_SHADER_PARAMETER_STRUCT()

class FRDGBuilder;
class FRHICommandList;
class FScene;
class FViewInfo;
class FSceneViewFamily;
class FRHIRayTracingShader;
class FGlobalShaderMap;
class FPathTracingLightFunctionMap;

bool PrepareSkyTexture(FRDGBuilder& GraphBuilder, FScene* Scene, const FViewInfo& View, bool SkylightEnabled, bool UseMISCompensation, FPathTracingSkylight* SkylightParameters);
RENDERER_API FRHIRayTracingShader* GetPathTracingDefaultMissShader(const FGlobalShaderMap* ShaderMap);
RENDERER_API FRHIRayTracingShader* GetPathTracingDefaultOpaqueHitShader(const FGlobalShaderMap* ShaderMap);
RENDERER_API FRHIRayTracingShader* GetPathTracingDefaultHiddenHitShader(const FGlobalShaderMap* ShaderMap);

RENDERER_API FRHIRayTracingShader* GetGPULightmassDefaultMissShader(const FGlobalShaderMap* ShaderMap);
RENDERER_API FRHIRayTracingShader* GetGPULightmassDefaultOpaqueHitShader(const FGlobalShaderMap* ShaderMap);
RENDERER_API FRHIRayTracingShader* GetGPULightmassDefaultHiddenHitShader(const FGlobalShaderMap* ShaderMap);

void PreparePathTracingRTPSO();
void PreparePathTracingCallableAndMissShaders(FRDGBuilder& GraphBuilder, FScene* Scene, const FSceneViewFamily& ViewFamily, TArrayView<FViewInfo> Views);
void PreparePathTracingHeterogeneousVolumes(FRDGBuilder& GraphBuilder, FScene* Scene, const TArrayView<FViewInfo>& Views);

const FPathTracingLightFunctionMap* GetPathTracingLightFunctionMap(FRDGBuilder& GraphBuilder);
void BindLightFunctionShadersPathTracing(
	FRHICommandList& RHICmdList,
	const FScene* Scene,
	const FPathTracingLightFunctionMap* PathTracingLightFunctionMap,
	const class FViewInfo& View,
	FRHIUniformBuffer* SceneUniformBuffer);

namespace PathTracing
{
	bool ShouldCompilePathTracingShadersForProject(EShaderPlatform ShaderPlatform);
	bool UsesDecals(const FSceneViewFamily& ViewFamily);
	bool UsesReferenceAtmosphere(const FViewInfo& View);
	bool NeedsPostProcessDOF(const FViewInfo& View);
	bool NeedsPostProcessMotionBlur();
	bool NeedsAntiAliasing(const FViewInfo& View);
	bool NeedsTonemapping();
	bool IsOutputInvalidateAllowed(EInvalidateReason InvalidateReason);

#if RHI_RAYTRACING
	/** Add the ray generation shaders the path tracer may dispatch for the view. */
	void PrepareRayTracing(const FViewInfo& View, const FScene& Scene, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	/** Setup the path tracing default miss shader of the view's material ray tracing pipeline. */
	void SetupDefaultMissShader(FRHICommandList& RHICmdList, const FViewInfo& View);
#endif
}
