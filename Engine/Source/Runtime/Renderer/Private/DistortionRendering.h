// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	DistortionRendering.h: Distortion rendering implementation.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "MeshPassProcessor.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphFwd.h"
#include "SceneRenderingAllocator.h"

class FPrimitiveSceneProxy;
struct FMeshPassProcessorRenderState;
class FViewInfo;
class FScene;
class FSceneView;
class FSceneViewFamily;
struct FSceneTexturesConfig;
struct FTranslucencyPassResourcesMap;
class FMaterial;
class FMaterialRenderProxy;

DECLARE_GPU_DRAWCALL_STAT_EXTERN(Distortion);

extern void SetupDistortionParams(FVector4f& DistortionParams, const FViewInfo& View);

EPixelFormat GetDistortionOffsetFormat(EShaderPlatform ShaderPlatform);

FRDGTextureRef CreateDistortionOffsetTexture(FRDGBuilder& GraphBuilder, FIntPoint Extent, uint8 NumSamples, EShaderPlatform ShaderPlatform, ETextureCreateFlags ExtraFlags = TexCreate_None);

// Whether distortion primitives mark their pixels in stencil so Apply and Merge only process distorted pixels.
// Mobile post-process distortion has no stencil available and applies to every pixel of a new scene color instead.
bool UseDistortionStencilMask(const FStaticShaderPlatform ShaderPlatform);

// Writes SceneColor distorted by the accumulated offsets into OutputTexture. With a StencilMaskDepthTexture only stencil-marked pixels are written.
void AddDistortionApplyPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef SceneColorTexture, FRDGTextureRef DistortionTexture, FRDGTextureRef OutputTexture, FRDGTextureRef StencilMaskDepthTexture);

// Copies stencil-marked pixels of DistortedSceneColorTexture back into SceneColorTexture and clears the stencil mask.
void AddDistortionMergePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef DistortedSceneColorTexture, FRDGTextureRef SceneColorTexture, FRDGTextureRef StencilMaskDepthTexture);

namespace UE::Distortion
{
	bool IsEnabled(const FSceneViewFamily& ViewFamily);

	bool ShouldRender(const FSceneViewFamily& ViewFamily, TArrayView<const FViewInfo> Views);

	void Render(
		FRDGBuilder& GraphBuilder,
		const FScene& Scene,
		const FSceneViewFamily& ViewFamily,
		TArrayView<FViewInfo> Views,
		FRDGTextureRef SceneColorTexture,
		FRDGTextureRef SceneDepthTexture,
		FRDGTextureRef SceneVelocityTexture,
		FTranslucencyPassResourcesMap& TranslucencyResourceMap);
}

class FDistortionMeshProcessor : public FSceneRenderingAllocatorObject<FDistortionMeshProcessor>, public FMeshPassProcessor
{
public:

	FDistortionMeshProcessor(
		const FScene* Scene, 
		ERHIFeatureLevel::Type FeatureLevel,
		const FSceneView* InViewIfDynamicMeshCommand, 
		const FMeshPassProcessorRenderState& InPassDrawRenderState, 
		const FMeshPassProcessorRenderState& InDistortionPassStateNoDepthTest,
		FMeshPassDrawListContext* InDrawListContext);

	virtual void AddMeshBatch(const FMeshBatch& RESTRICT MeshBatch, uint64 BatchElementMask, const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy, int32 StaticMeshId = -1) override final;
	virtual void CollectPSOInitializers(const FSceneTexturesConfig& SceneTexturesConfig, const FMaterial& Material, const FPSOPrecacheVertexFactoryData& VertexFactoryData, const FPSOPrecacheParams& PreCacheParams, TArray<FPSOPrecacheData>& PSOInitializers) override final;

	FMeshPassProcessorRenderState PassDrawRenderState;
	FMeshPassProcessorRenderState PassDrawRenderStateNoDepthTest;

private:
	bool TryAddMeshBatch(
		const FMeshBatch& RESTRICT MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy,
		int32 StaticMeshId,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material);

	bool Process(
		const FMeshBatch& MeshBatch,
		uint64 BatchElementMask,
		const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy,
		int32 StaticMeshId,
		const FMaterialRenderProxy& RESTRICT MaterialRenderProxy,
		const FMaterial& RESTRICT MaterialResource,
		ERasterizerFillMode MeshFillMode,
		ERasterizerCullMode MeshCullMode);
};