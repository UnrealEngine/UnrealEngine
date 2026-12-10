// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/TransactionallySafeMutex.h"
#include "PathTracingResources.h"
#include "ShaderParameterMacros.h"
#include "PathTracingOutputInvalidateReason.h"
#include "SceneExtensions.h"
#include "SceneRendering.h"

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

/**
 * Owns the scene's path tracing invalidation state and renders path traced views.
 * Invalidate and GetInvalidationCounter are thread safe; the other methods require the render thread.
 */
class FPathTracingSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(, FPathTracingSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	/** Increments the invalidation counter unless invalidations for this reason are disabled. No-op without ray tracing support. */
	void Invalidate(PathTracing::EInvalidateReason InvalidateReason);

	uint32 GetInvalidationCounter();

#if RHI_RAYTRACING
	/**
	 * Restarts the accumulation of the view state when its camera, projection or the scene changed since its previous frame.
	 * ViewState must still hold the previous frame's view info. SceneInvalidationCounter is one GetInvalidationCounter() result shared by all views of the frame.
	 */
	void UpdateViewState(const FViewInfo& View, FSceneViewState& ViewState, uint32 SceneInvalidationCounter) const;

	/** Path traces one view into the scene color and depth, and fills the denoiser and post processing inputs. */
	void Render(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		TArray<FViewInfo>& Views,
		TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTexturesUniformBuffer,
		FRDGTextureRef SceneColorOutputTexture,
		FRDGTextureRef SceneDepthOutputTexture,
		const FVisibleLightInfoArray& VisibleLightInfos,
		FRHIGPUMask AllViewsGPUMask,
		FSceneRendererBase::FSceneOnScreenMessagesDelegate& OnGetOnScreenMessages,
		FPathTracingResources& OutPathTracingResources);
#endif

private:
	friend class FAutoRTFMPathTracingInvalidationTest;

	UE::FTransactionallySafeMutex InvalidationMutex;
	uint32 InvalidationCounter = 0;
};
