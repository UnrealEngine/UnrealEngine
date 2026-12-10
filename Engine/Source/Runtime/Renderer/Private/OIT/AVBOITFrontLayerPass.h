// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AVBOIT.h"
#include "BasePassRendering.h"
#include "FogRendering.h"
#include "MeshMaterialShader.h"
#include "ScreenPass.h"

class FSceneRenderer;
class FViewInfo;

// Uniform buffer bound to the AVBOIT front layer mesh pass and its Nanite bin replay. SceneTextures is required by
// translucent materials that sample depth (depth fade etc); NaniteTranslucency feeds the Nanite vertex factory.
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FAVBOITFrontLayerPassUniformParameters, )
	SHADER_PARAMETER_STRUCT(FSceneTextureUniformParameters, SceneTextures)
	SHADER_PARAMETER_STRUCT(FNaniteTranslucencyParameters, NaniteTranslucency)
	SHADER_PARAMETER_STRUCT(FFogUniformParameters, Fog)				// Height fog fading the recorded modulate / thin translucent filters, as in the base pass
	// Material inputs the translucent base pass also provides (SceneColor and EyeAdaptation material expressions), so opacity agrees with it.
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorCopyTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, SceneColorCopySampler)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)
	SHADER_PARAMETER(uint32, CurrentBucket)	// ETranslucencyPass the front layer is rendered for; draws tagged with another bucket discard
END_GLOBAL_SHADER_PARAMETER_STRUCT()

// Material shaders that keep the nearest AVBOIT translucent surface per pixel: depth test + write, outputting the
// surface's per-channel transmittance. Compiled for regular vertex factories and FNaniteTranslucencyFactory.
class FAVBOITFrontLayerVS : public FMeshMaterialShader
{
	DECLARE_SHADER_TYPE(FAVBOITFrontLayerVS, MeshMaterial);

public:
	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FMeshMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);

	FAVBOITFrontLayerVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{}
	FAVBOITFrontLayerVS() = default;
};

// The translucency bucket a front layer draw belongs to (its ETranslucencyPass), so a bucket's front layer only keeps its own surfaces: the
// mesh pass holds every bucket's draws. AVBOIT_FRONT_LAYER_ANY_BUCKET for Nanite bins, which the replay filters per bucket.
class FAVBOITFrontLayerShaderElementData : public FMeshMaterialShaderElementData
{
public:
	uint32 Bucket = AVBOIT_FRONT_LAYER_ANY_BUCKET;
};

class FAVBOITFrontLayerPS : public FMeshMaterialShader
{
	DECLARE_SHADER_TYPE(FAVBOITFrontLayerPS, MeshMaterial);

public:
	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FMeshMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);

	FAVBOITFrontLayerPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{
		FrontLayerBucket.Bind(Initializer.ParameterMap, TEXT("FrontLayerBucket"));
	}
	FAVBOITFrontLayerPS() = default;

	void GetShaderBindings(
		const FRenderSceneInterface* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FAVBOITFrontLayerShaderElementData& ShaderElementData,
		FMeshDrawSingleShaderBindings& ShaderBindings) const
	{
		FMeshMaterialShader::GetShaderBindings(Scene, FeatureLevel, PrimitiveSceneProxy, MaterialRenderProxy, Material, ShaderElementData, ShaderBindings);
		ShaderBindings.Add(FrontLayerBucket, ShaderElementData.Bucket);
	}

private:
	LAYOUT_FIELD(FShaderParameter, FrontLayerBucket);
};

// Whether a material takes part in the front layer: everything that splats extinction, except after-motion-blur
// translucency, which renders without a depth test against unjittered matrices.
bool ShouldRenderInAVBOITFrontLayerPass(bool bShouldRenderInMainPass, const FMaterial& Material);

bool GetAVBOITFrontLayerShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	TShaderRef<FAVBOITFrontLayerVS>& VertexShader,
	TShaderRef<FAVBOITFrontLayerPS>& PixelShader
);

namespace AVBOIT
{
	// Binds the exact front layer (r.AVBOIT.ExactFrontLayer) for the next translucency bucket of View, rendering it first
	// unless the one already rendered matches the bucket's viewport and depth. Unbinds it for buckets it does not apply to.
	// Call before the bucket's translucent base pass uniform buffer is created.
	//   Viewport / ViewportScale / ViewParameters: what the bucket's base pass draws with.
	//   SourceDepth: the depth the bucket's base pass tests against; seeds the front layer depth.
	//   SceneColorCopyTexture: the scene color copy the bucket's base pass binds (may be null).
	void PrepareFrontLayer(
		FRDGBuilder& GraphBuilder,
		const FSceneRenderer& SceneRenderer,
		FViewInfo& View,
		int32 ViewIndex,
		ETranslucencyPass::Type TranslucencyPass,
		const FScreenPassTextureViewport& Viewport,
		float ViewportScale,
		const FViewShaderParameters& ViewParameters,
		FRDGTextureRef SourceDepth,
		FRDGTextureRef SceneColorCopyTexture,
		const TArrayView<Nanite::FRasterResults>& NaniteRasterResults
	);
}
