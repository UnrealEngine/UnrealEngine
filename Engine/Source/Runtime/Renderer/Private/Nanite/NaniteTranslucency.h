// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ShaderParameters.h"
#include "VertexFactory.h"
#include "GlobalRenderResources.h"
#include "NaniteDefinitions.h"
#include "NaniteShared.h"
#include "TranslucentPassResource.h"
#include "BasePassRendering.h"
#include "MeshPassProcessor.h"
#include "OIT/AVBOITExtinctionPass.h"
#include "OIT/AVBOITFrontLayerPass.h"
#include "FrontLayerTranslucency.h"

// Vertex factory that performs Nanite translucent material shading.
class FNaniteTranslucencyFactory final : public FVertexFactory
{
	DECLARE_VERTEX_FACTORY_TYPE(FNaniteTranslucencyFactory);

public:
	FNaniteTranslucencyFactory(ERHIFeatureLevel::Type FeatureLevel);
	~FNaniteTranslucencyFactory();

	virtual void InitRHI(FRHICommandListBase& RHICmdList) override final;

	static bool ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};

class FViewInfo;
class FScreenPassTextureViewport;
class FNaniteTranslucencyParameters;
class FTranslucentBasePassParameters;

namespace Nanite
{

struct FRasterResults;

void SetTranslucencyParameters(
	FRDGBuilder& GraphBuilder,
	const FScene* Scene,
	const FViewInfo& View,
	const Nanite::FRasterResults* RasterResults,
	FNaniteTranslucencyParameters& Parameters
);

void RenderTranslucency(
	FRDGBuilder& GraphBuilder,
	const FSceneRenderer& SceneRenderer,
	FViewInfo& View, int32 ViewIndex,
	FScreenPassTextureViewport Viewport,
	float ViewportScale,
	FRDGTextureMSAA SceneColorTexture,
	ERenderTargetLoadAction SceneColorLoadAction,
	FRDGTextureRef SceneDepthTexture,
	FTranslucentBasePassParameters* PassParameters,
	TRDGUniformBufferRef<FTranslucentBasePassUniformParameters> BasePassParameters,
	ETranslucencyPass::Type TranslucencyPass,
	FRDGBufferRef RasterBinArgs,
	const FNaniteTranslucencyContext& TranslucencyContext,
	// AVBOIT active for Nanite: false draws every bin except materials opting out of AVBOIT (UMaterial::OITWeights None)
	// through AVBOIT; true draws only those, conventionally (bind the color target). No-op when AVBOIT is not active.
	bool bAVBOITOptOutBinsOnly = false
);

// Whether any translucency bin's material opts out of AVBOIT (UMaterial::OITWeights None).
bool HasAVBOITOptOutTranslucencyBins(const FNaniteTranslucencyContext& TranslucencyContext);

// Whether any translucency bin's material has the given OIT weights (UMaterial::OITWeights).
bool HasTranslucencyBinsWithOITWeights(const FNaniteTranslucencyContext& TranslucencyContext, EMaterialOITWeights Weights);

// AVBOIT extinction splat: replays the translucent raster bins at the froxel grid resolution
// with the extinction shaders, accumulating into the froxel volume through UAV atomics.
void RenderTranslucencyExtinction(
	FRDGBuilder& GraphBuilder,
	const FSceneRenderer& SceneRenderer,
	FViewInfo& View,
	TRDGUniformBufferRef<FAVBOITExtinctionPassUniformParameters> ExtinctionPassUniformBuffer,
	const FRasterResults& RasterResults
);

// AVBOIT extinction splat, software (compute) rasterizer path: a dedicated Nanite cull at froxel-grid
// resolution routes translucent clusters through the SW rasterizer's EXTINCTION_SPLAT permutation, which
// evaluates the material and splats extinction into the froxel volume. Coarser LODs (grid resolution) make
// this far cheaper than the hardware bin-replay path for tiny/sub-pixel triangles. Gated by UseNaniteSWExtinction().
void RenderTranslucencyExtinctionSW(
	FRDGBuilder& GraphBuilder,
	const FSceneRenderer& SceneRenderer,
	FViewInfo& View,
	TRDGUniformBufferRef<FAVBOITExtinctionPassUniformParameters> ExtinctionPassUniformBuffer
);

// True when r.AVBOIT.NaniteSWExtinction selects the software extinction rasterizer over the hardware bin replay.
bool UseNaniteSWExtinction();

// Per-pass resources a translucency bin replay needs outside the main translucency pass.
struct FTranslucencyBinReplay
{
	bool IsValid() const { return IndirectArgs != nullptr; }

	FRDGBufferRef IndirectArgs = nullptr;
	TRDGUniformBufferRef<FNaniteRasterUniformParameters> NaniteRaster = nullptr;
	TRDGUniformBufferRef<FNaniteShadingUniformParameters> NaniteShading = nullptr;
};

// Indirect args in the vertex shader layout (transcoded when the main raster used another) plus the raster and
// shading uniform buffers the factory's cluster fetch needs. Shared by the extinction splat and front layer replays.
FTranslucencyBinReplay PrepareTranslucencyBinReplay(
	FRDGBuilder& GraphBuilder,
	const FSceneRenderer& SceneRenderer,
	const FViewInfo& View,
	const FNaniteTranslucencyContext& TranslucencyContext,
	const FRasterResults& RasterResults,
	const TCHAR* TranscodeDebugName
);

// AVBOIT exact front layer: replays the main cull's translucency bins at the bucket's translucency viewport with the
// front layer shaders (depth test + write into FrontLayerDepth, transmittance into FrontLayerTransmittance).
void RenderAVBOITFrontLayer(
	FRDGBuilder& GraphBuilder,
	const FSceneRenderer& SceneRenderer,
	FViewInfo& View,
	const FViewShaderParameters& ViewParameters,
	float ViewportScale,
	ETranslucencyPass::Type TranslucencyPass,	// Only bins this translucency bucket draws
	TRDGUniformBufferRef<FAVBOITFrontLayerPassUniformParameters> FrontLayerPassUniformBuffer,
	const FRasterResults& RasterResults,
	FRDGTextureRef FrontLayerTransmittance,
	FRDGTextureRef FrontLayerDepth
);

// On-screen SW/HW cluster split of the translucent extinction population, via ShaderPrint. Scoped to the raster
// groups backing the cull's translucent bins (opaque clusters share the group meta), so it stays consistent with
// the extinction overlay and works in every mode - pass the extinction cull's results in the SW/hybrid modes, or
// the main cull's results in the HW-only mode. Self-gates on r.AVBOIT.NaniteSWExtinction.ShowStats.
void AddNaniteExtinctionStats(
	FRDGBuilder& GraphBuilder,
	FViewInfo& View,
	const FRasterResults& RasterResults
);

class FTranslucencyFactoryResource : public FRenderResource
{
public:
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	virtual void ReleaseRHI() override;

	FNaniteTranslucencyFactory* GetVertexFactory() { return VertexFactory; }

private:
	FNaniteTranslucencyFactory* VertexFactory = nullptr;
};

extern TGlobalResource<FTranslucencyFactoryResource> GTranslucencyFactoryResource;

}

struct FNaniteTranslucencyPassData
{
	// The material shader map every shader reference below points into. Held so a raster bin that outlives a recompile (its
	// entry keeps the first registration's pass data, see FNaniteRasterPipelines::Register) never dereferences freed shaders.
	TRefCountPtr<FMaterialShaderMap> ShaderMap;

	TShaderRef<TBasePassMeshShaderPolicyParamType<FUniformLightMapPolicy>> TypedMeshShader;
	TShaderRef<TBasePassVertexShaderPolicyParamType<FUniformLightMapPolicy>> TypedVertexShader;
	TShaderRef<TBasePassPixelShaderPolicyParamType<FUniformLightMapPolicy>> TypedPixelShader;
	const FMaterialRenderProxy* MaterialProxy = nullptr;
	const FMaterial* Material = nullptr;
	FMeshDrawShaderBindings ShaderBindingsMSPS;
	FMeshDrawShaderBindings ShaderBindingsVSPS;

	// AVBOIT weighted-accumulation pixel shader permutation and its bindings
	// (same MS/VS, different PS). Selected at draw time when the bucket runs
	// in AVBOIT mode so r.AVBOIT can toggle without a pipeline cache rebuild.
	TShaderRef<TBasePassPixelShaderPolicyParamType<FUniformLightMapPolicy>> TypedPixelShaderAVBOIT;
	FMeshDrawShaderBindings ShaderBindingsMSPSAVBOIT;
	FMeshDrawShaderBindings ShaderBindingsVSPSAVBOIT;

	// AVBOIT extinction splat shaders.
	// Invalid when the material never splats (additive) or AVBOIT is unsupported.
	TShaderRef<FAVBOITExtinctionVS> AVBOITExtinctionVertexShader;
	TShaderRef<FAVBOITExtinctionPS> AVBOITExtinctionPixelShader;
	FMeshDrawShaderBindings ShaderBindingsAVBOITExtinctionVSPS;

	// AVBOIT exact front layer shaders. Invalid when the material is not part of the front layer.
	TShaderRef<FAVBOITFrontLayerVS> AVBOITFrontLayerVertexShader;
	TShaderRef<FAVBOITFrontLayerPS> AVBOITFrontLayerPixelShader;
	FMeshDrawShaderBindings ShaderBindingsAVBOITFrontLayerVSPS;

	// Front layer GBuffer shaders, for the Lumen reflection / MegaLights front layer.
	// Invalid when Lumen is unsupported for the platform.
	TShaderRef<FFrontLayerTranslucencyGBufferVS> FrontLayerVertexShader;
	TShaderRef<FFrontLayerTranslucencyGBufferPS> FrontLayerPixelShader;
	FMeshDrawShaderBindings ShaderBindingsFrontLayerVSPS;
};
