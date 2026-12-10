// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
	Exact front layer for AVBOIT (r.AVBOIT.ExactFrontLayer).

	Renders the AVBOIT translucent draws of one translucency bucket (mesh pass + Nanite bin replay) at the bucket's translucency
	viewport with depth test + write, keeping per pixel the nearest surface's depth and transmittance. Rendered per bucket: the mesh
	pass holds every bucket's draws, tagged with their bucket (FAVBOITFrontLayerShaderElementData), and the Nanite replay filters bins.
	The base pass gives that surface weight 1 and caps everything behind it at its transmittance (AVBOITApplyFrontLayer), resolving
	near-coincident layer stacks the froxel volume cannot order.
*/

#include "AVBOITFrontLayerPass.h"
#include "DeferredShadingRenderer.h"
#include "MeshPassProcessor.inl"
#include "Nanite/NaniteTranslucency.h"
#include "PixelShaderUtils.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "SceneTextureParameters.h"
#include "SystemTextures.h"

IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FAVBOITFrontLayerPassUniformParameters, "AVBOITFrontLayerPass", SceneTextures);

static bool ShouldCompileAVBOITFrontLayerShaders(const FMeshMaterialShaderPermutationParameters& Parameters)
{
	// Same population as the extinction splat (additive never attenuates, so never occludes).
	return AVBOIT::IsSupportedForProject(Parameters.Platform)
		&& IsTranslucentBlendMode(Parameters.MaterialParameters)
		&& Parameters.MaterialParameters.BlendMode != BLEND_Additive
		&& Parameters.MaterialParameters.MaterialDomain == MD_Surface
		&& EMaterialOITWeights(Parameters.MaterialParameters.OITWeights) == EMaterialOITWeights::Froxel;
}

bool FAVBOITFrontLayerVS::ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
{
	return ShouldCompileAVBOITFrontLayerShaders(Parameters);
}

void FAVBOITFrontLayerVS::ModifyCompilationEnvironment(const FMeshMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	OutEnvironment.SetDefine(TEXT("AVBOIT_FRONT_LAYER_PASS"), 1);
}

bool FAVBOITFrontLayerPS::ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
{
	return ShouldCompileAVBOITFrontLayerShaders(Parameters);
}

void FAVBOITFrontLayerPS::ModifyCompilationEnvironment(const FMeshMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	OutEnvironment.SetDefine(TEXT("AVBOIT_FRONT_LAYER_PASS"), 1);
}

IMPLEMENT_MATERIAL_SHADER_TYPE(, FAVBOITFrontLayerVS, TEXT("/Engine/Private/AVBOIT/AVBOITFrontLayerPass.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FAVBOITFrontLayerPS, TEXT("/Engine/Private/AVBOIT/AVBOITFrontLayerPass.usf"), TEXT("MainPS"), SF_Pixel);

class FAVBOITFrontLayerClearPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAVBOITFrontLayerClearPS);
	SHADER_USE_PARAMETER_STRUCT(FAVBOITFrontLayerClearPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SourceDepthTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return AVBOIT::IsSupportedForProject(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FAVBOITFrontLayerClearPS, "/Engine/Private/AVBOIT/AVBOITFrontLayerPass.usf", "ClearPS", SF_Pixel);

// After motion blur translucency renders without a depth test against unjittered matrices, and materials disabling the depth
// test draw over opaque geometry: neither can be found by a depth-tested pass seeded with the opaque depth. Both keep their
// froxel weight. (After motion blur materials rendered in the combined TPT_AllTranslucency bucket would qualify, but the
// mesh pass is shared by every bucket and cannot tell.)
bool ShouldRenderInAVBOITFrontLayerPass(bool bShouldRenderInMainPass, const FMaterial& Material)
{
	return ShouldRenderInAVBOITExtinctionPass(bShouldRenderInMainPass, Material)
		&& !Material.IsTranslucencyAfterMotionBlurEnabled()
		&& !Material.ShouldDisableDepthTest();
}

bool GetAVBOITFrontLayerShaders(
	const FMaterial& Material,
	const FVertexFactoryType* VertexFactoryType,
	TShaderRef<FAVBOITFrontLayerVS>& VertexShader,
	TShaderRef<FAVBOITFrontLayerPS>& PixelShader)
{
	FMaterialShaderTypes ShaderTypes;
	ShaderTypes.AddShaderType<FAVBOITFrontLayerVS>();
	ShaderTypes.AddShaderType<FAVBOITFrontLayerPS>();

	FMaterialShaders Shaders;
	if (!Material.TryGetShaders(ShaderTypes, VertexFactoryType, Shaders))
	{
		return false;
	}

	Shaders.TryGetVertexShader(VertexShader);
	Shaders.TryGetPixelShader(PixelShader);
	return true;
}

static const EPixelFormat GAVBOITFrontLayerTransmittanceFormat = PF_A2B10G10R10;
static const ETextureCreateFlags GAVBOITFrontLayerDepthFlags = TexCreate_DepthStencilTargetable | TexCreate_ShaderResource;

class FAVBOITFrontLayerMeshProcessor : public FSceneRenderingAllocatorObject<FAVBOITFrontLayerMeshProcessor>, public FMeshPassProcessor
{
public:
	FAVBOITFrontLayerMeshProcessor(const FScene* Scene, ERHIFeatureLevel::Type InFeatureLevel, const FSceneView* InViewIfDynamicMeshCommand, const FMeshPassProcessorRenderState& InPassDrawRenderState, FMeshPassDrawListContext* InDrawListContext)
		: FMeshPassProcessor(EMeshPass::AVBOITFrontLayer, Scene, InFeatureLevel, InViewIfDynamicMeshCommand, InDrawListContext)
		, PassDrawRenderState(InPassDrawRenderState)
	{}

	virtual void AddMeshBatch(const FMeshBatch& RESTRICT MeshBatch, uint64 BatchElementMask, const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy, int32 StaticMeshId = -1) override final;

	virtual void CollectPSOInitializers(
		const FSceneTexturesConfig& SceneTexturesConfig,
		const FMaterial& Material,
		const FPSOPrecacheVertexFactoryData& VertexFactoryData,
		const FPSOPrecacheParams& PreCacheParams,
		TArray<FPSOPrecacheData>& PSOInitializers) override final
	{
		if (!AVBOIT::IsSupportedForProject(GetFeatureLevelShaderPlatform(FeatureLevel))
			|| !ShouldRenderInAVBOITFrontLayerPass(PreCacheParams.bRenderInMainPass, Material))
		{
			return;
		}

		TMeshProcessorShaders<FAVBOITFrontLayerVS, FAVBOITFrontLayerPS> PassShaders;
		if (!GetAVBOITFrontLayerShaders(Material, VertexFactoryData.VertexFactoryType, PassShaders.VertexShader, PassShaders.PixelShader))
		{
			return;
		}

		const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(PreCacheParams);
		const ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
		const ERasterizerCullMode MeshCullMode = ComputeMeshCullMode(Material, OverrideSettings);

		// Matches the targets created in RenderFrontLayer.
		FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo;
		RenderTargetsInfo.NumSamples = 1;
		AddRenderTargetInfo(GAVBOITFrontLayerTransmittanceFormat, TexCreate_RenderTargetable | TexCreate_ShaderResource, RenderTargetsInfo);
		SetupDepthStencilInfo(PF_DepthStencil, GAVBOITFrontLayerDepthFlags, ERenderTargetLoadAction::ELoad,
			ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop, RenderTargetsInfo);

		AddGraphicsPipelineStateInitializer(
			VertexFactoryData,
			Material,
			PassDrawRenderState,
			RenderTargetsInfo,
			PassShaders,
			MeshFillMode,
			MeshCullMode,
			(EPrimitiveType)PreCacheParams.PrimitiveType,
			EMeshPassFeatures::Default,
			true /*bRequired*/,
			PSOInitializers);
	}

	FMeshPassProcessorRenderState PassDrawRenderState;
};

// The AVBOIT translucency bucket (ETranslucencyPass) the base pass draws this mesh in, following FBasePassMeshProcessor::TryAddMeshBatch:
// the combined bucket without separate translucency, otherwise standard or after DOF, with the auto before-DOF boundary moving after-DOF
// translucency behind it into the standard bucket. After motion blur translucency never reaches the front layer. TPT_MAX: no AVBOIT bucket
// draws the mesh (after-DOF colored transmittance only, which only the after-DOF modulate pass draws).
static uint32 GetFrontLayerBucket(const FMaterial& Material, const FPrimitiveSceneProxy& PrimitiveSceneProxy, const FSceneView* View)
{
	if (!View || !View->bIsViewInfo)
	{
		return AVBOIT_FRONT_LAYER_ANY_BUCKET;
	}
	if (!View->Family->AllowTranslucencyAfterDOF())
	{
		return ETranslucencyPass::TPT_AllTranslucency;
	}

	const float AutoBeforeDOFTranslucencyBoundary = static_cast<const FViewInfo*>(View)->AutoBeforeDOFTranslucencyBoundary;
	const bool bAfterDOF = Material.IsTranslucencyAfterDOFEnabled()
		&& !(AutoBeforeDOFTranslucencyBoundary > 0.0f && IsInAutoBeforeDOFTranslucencyBackground(PrimitiveSceneProxy, *View, AutoBeforeDOFTranslucencyBoundary));
	if (bAfterDOF && Material.GetBlendMode() == BLEND_ColoredTransmittanceOnly)
	{
		return ETranslucencyPass::TPT_MAX;
	}
	return bAfterDOF ? ETranslucencyPass::TPT_TranslucencyAfterDOF : ETranslucencyPass::TPT_TranslucencyStandard;
}

void FAVBOITFrontLayerMeshProcessor::AddMeshBatch(const FMeshBatch& RESTRICT MeshBatch, uint64 BatchElementMask, const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy, int32 StaticMeshId)
{
	if (!MeshBatch.bUseForMaterial || !PrimitiveSceneProxy)
	{
		return;
	}

	const FMaterialRenderProxy* MaterialRenderProxy = MeshBatch.MaterialRenderProxy;
	while (MaterialRenderProxy)
	{
		const FMaterial* Material = MaterialRenderProxy->GetMaterialNoFallback(FeatureLevel);
		if (Material)
		{
			if (!ShouldRenderInAVBOITFrontLayerPass(PrimitiveSceneProxy->ShouldRenderInMainPass(), *Material))
			{
				return;
			}

			TMeshProcessorShaders<FAVBOITFrontLayerVS, FAVBOITFrontLayerPS> PassShaders;
			if (GetAVBOITFrontLayerShaders(*Material, MeshBatch.VertexFactory->GetType(), PassShaders.VertexShader, PassShaders.PixelShader))
			{
				FAVBOITFrontLayerShaderElementData ShaderElementData;
				ShaderElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch, StaticMeshId, false);
				ShaderElementData.Bucket = GetFrontLayerBucket(*Material, *PrimitiveSceneProxy, ViewIfDynamicMeshCommand);
				if (ShaderElementData.Bucket == ETranslucencyPass::TPT_MAX)
				{
					return;
				}

				// Same cull mode as the base pass, so the recorded surface is one the base pass shades.
				const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
				const ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(*Material, OverrideSettings);
				const ERasterizerCullMode MeshCullMode = ComputeMeshCullMode(*Material, OverrideSettings);
				const FMeshDrawCommandSortKey SortKey = CalculateMeshStaticSortKey(PassShaders.VertexShader, PassShaders.PixelShader);

				BuildMeshDrawCommands(
					MeshBatch,
					BatchElementMask,
					PrimitiveSceneProxy,
					*MaterialRenderProxy,
					*Material,
					PassDrawRenderState,
					PassShaders,
					MeshFillMode,
					MeshCullMode,
					SortKey,
					EMeshPassFeatures::Default,
					ShaderElementData);
				return;
			}
		}

		MaterialRenderProxy = MaterialRenderProxy->GetFallback(FeatureLevel);
	}
}

FMeshPassProcessor* CreateAVBOITFrontLayerPassProcessor(ERHIFeatureLevel::Type FeatureLevel, const FScene* Scene, const FSceneView* InViewIfDynamicMeshCommand, FMeshPassDrawListContext* InDrawListContext)
{
	FMeshPassProcessorRenderState PassState;
	PassState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
	PassState.SetBlendState(TStaticBlendState<>::GetRHI());

	return new FAVBOITFrontLayerMeshProcessor(Scene, FeatureLevel, InViewIfDynamicMeshCommand, PassState, InDrawListContext);
}

REGISTER_MESHPASSPROCESSOR_AND_PSOCOLLECTOR(AVBOITFrontLayerPass, CreateAVBOITFrontLayerPassProcessor, EShadingPath::Deferred, EMeshPass::AVBOITFrontLayer, EMeshPassFlags::MainView);

BEGIN_SHADER_PARAMETER_STRUCT(FAVBOITFrontLayerMeshPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FAVBOITFrontLayerPassUniformParameters, AVBOITFrontLayerPass)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

namespace AVBOIT
{

static void RenderFrontLayer(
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
	FParallelMeshDrawCommandPass* MeshPass,
	const Nanite::FRasterResults* NaniteRaster)
{
	FAVBOITViewResources& Resources = View.AVBOIT;

	RDG_EVENT_SCOPE(GraphBuilder, "AVBOIT::FrontLayer %dx%d", Viewport.Rect.Width(), Viewport.Rect.Height());

	// Same extent as the source depth, so the clear reads it 1:1 and the base pass reads the front layer at its SvPosition.
	const FIntPoint Extent = SourceDepth->Desc.Extent;
	FRDGTextureRef FrontLayerDepth = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Extent, PF_DepthStencil, FClearValueBinding::DepthFar, GAVBOITFrontLayerDepthFlags),
		TEXT("AVBOIT.FrontLayerDepth"));
	FRDGTextureRef FrontLayerTransmittance = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Extent, GAVBOITFrontLayerTransmittanceFormat, FClearValueBinding::White, TexCreate_RenderTargetable | TexCreate_ShaderResource),
		TEXT("AVBOIT.FrontLayerTransmittance"));

	// Seed depth + clear transmittance over the viewport. Outside it, the base pass never reads.
	{
		FAVBOITFrontLayerClearPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FAVBOITFrontLayerClearPS::FParameters>();
		PassParameters->SourceDepthTexture = SourceDepth;
		PassParameters->RenderTargets[0] = FRenderTargetBinding(FrontLayerTransmittance, ERenderTargetLoadAction::ENoAction);
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(FrontLayerDepth, ERenderTargetLoadAction::ENoAction, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);

		TShaderMapRef<FAVBOITFrontLayerClearPS> PixelShader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			View.ShaderMap,
			RDG_EVENT_NAME("AVBOIT::FrontLayerClear"),
			PixelShader,
			PassParameters,
			Viewport.Rect,
			nullptr /*BlendState*/,
			nullptr /*RasterizerState*/,
			TStaticDepthStencilState<true, CF_Always>::GetRHI());
	}

	FAVBOITFrontLayerPassUniformParameters& UniformParameters = *GraphBuilder.AllocParameters<FAVBOITFrontLayerPassUniformParameters>();
	SetupSceneTextureUniformParameters(GraphBuilder, View.GetSceneTexturesChecked(), View.FeatureLevel, ESceneTextureSetupMode::All & ~ESceneTextureSetupMode::SceneColor, UniformParameters.SceneTextures);
	UniformParameters.CurrentBucket = uint32(TranslucencyPass);
	SetupFogUniformParameters(GraphBuilder, View, UniformParameters.Fog);
	UniformParameters.SceneColorCopyTexture = SceneColorCopyTexture ? SceneColorCopyTexture : GSystemTextures.GetBlackDummy(GraphBuilder);
	UniformParameters.SceneColorCopySampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	UniformParameters.EyeAdaptationBuffer = GraphBuilder.CreateSRV(GetEyeAdaptationBuffer(GraphBuilder, View));
	Nanite::SetTranslucencyParameters(GraphBuilder, SceneRenderer.Scene, View, NaniteRaster, UniformParameters.NaniteTranslucency);
	TRDGUniformBufferRef<FAVBOITFrontLayerPassUniformParameters> UniformBuffer = GraphBuilder.CreateUniformBuffer(&UniformParameters);

	if (MeshPass)
	{
		FAVBOITFrontLayerMeshPassParameters* PassParameters = GraphBuilder.AllocParameters<FAVBOITFrontLayerMeshPassParameters>();
		PassParameters->View = ViewParameters;
		PassParameters->AVBOITFrontLayerPass = UniformBuffer;
		PassParameters->RenderTargets[0] = FRenderTargetBinding(FrontLayerTransmittance, ERenderTargetLoadAction::ELoad);
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(FrontLayerDepth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);

		// The instance culling commands are built once per frame and shared by every viewport the front layer renders at. The
		// copy below only declares the culling buffers to RDG: with deferred (batched) culling, BuildRenderingCommands keeps a
		// pointer to the cached struct and patches its byte offsets later, so the draw must read the cached struct itself.
		if (!Resources.FrontLayerInstanceCullingDrawParams)
		{
			FInstanceCullingDrawParams* InstanceCullingDrawParams = GraphBuilder.AllocParameters<FInstanceCullingDrawParams>();
			MeshPass->BuildRenderingCommands(GraphBuilder, SceneRenderer.Scene->GPUScene, *InstanceCullingDrawParams);
			Resources.FrontLayerInstanceCullingDrawParams = InstanceCullingDrawParams;
		}
		PassParameters->InstanceCullingDrawParams = *Resources.FrontLayerInstanceCullingDrawParams;

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("AVBOIT::FrontLayer(Meshes)"),
			PassParameters,
			ERDGPassFlags::Raster,
			[&View, MeshPass, CullingDrawParams = Resources.FrontLayerInstanceCullingDrawParams, ViewportScale](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FSceneRenderer::SetStereoViewport(RHICmdList, View, ViewportScale);
				MeshPass->Draw(RHICmdList, CullingDrawParams);
			});
	}

	if (NaniteRaster)
	{
		Nanite::RenderAVBOITFrontLayer(GraphBuilder, SceneRenderer, View, ViewParameters, ViewportScale, TranslucencyPass, UniformBuffer, *NaniteRaster, FrontLayerTransmittance, FrontLayerDepth);
	}

	Resources.FrontLayerDepth = FrontLayerDepth;
	Resources.FrontLayerTransmittance = FrontLayerTransmittance;
	Resources.FrontLayerSourceDepth = SourceDepth;
	Resources.FrontLayerViewRect = Viewport.Rect;
	Resources.FrontLayerPass = TranslucencyPass;
}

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
	const TArrayView<Nanite::FRasterResults>& NaniteRasterResults)
{
	FAVBOITViewResources& Resources = View.AVBOIT;
	Resources.bFrontLayerBound = false;

	// After motion blur translucency renders without a depth test against unjittered matrices: no front layer to match.
	// The single sample depth target cannot seed from MSAA depth.
	if (!IsExactFrontLayerEnabled()
		|| !Resources.IsValid()
		|| Resources.IsWeightedBlended()
		|| !ShouldApplyToTranslucencyPass(TranslucencyPass)
		|| TranslucencyPass == ETranslucencyPass::TPT_TranslucencyAfterMotionBlur
		|| !SourceDepth
		|| SourceDepth->Desc.NumSamples != 1)
	{
		return;
	}

	// Each bucket keeps only its own surfaces (FAVBOITFrontLayerShaderElementData), so the bucket is part of what can be reused.
	if (Resources.FrontLayerDepth && Resources.FrontLayerPass == TranslucencyPass && Resources.FrontLayerSourceDepth == SourceDepth
		&& Resources.FrontLayerViewRect == Viewport.Rect)
	{
		Resources.bFrontLayerBound = true;
		return;
	}

	FParallelMeshDrawCommandPass* MeshPass = IsNonNaniteTranslucencyEnabled() ? View.ParallelMeshDrawCommandPasses[EMeshPass::AVBOITFrontLayer] : nullptr;
	if (MeshPass && !MeshPass->HasAnyDraw())
	{
		MeshPass = nullptr;
	}

	const Nanite::FRasterResults* NaniteRaster = NaniteRasterResults.IsValidIndex(ViewIndex) ? &NaniteRasterResults[ViewIndex] : nullptr;
	if (NaniteRaster && (!IsNaniteTranslucencyEnabled() || NaniteRaster->TranslucencyContext.TranslucencyBins.Num() == 0))
	{
		NaniteRaster = nullptr;
	}

	if (!MeshPass && !NaniteRaster)
	{
		return;
	}

	RenderFrontLayer(GraphBuilder, SceneRenderer, View, ViewIndex, TranslucencyPass, Viewport, ViewportScale, ViewParameters, SourceDepth, SceneColorCopyTexture, MeshPass, NaniteRaster);
	Resources.bFrontLayerBound = true;
}

} // namespace AVBOIT
