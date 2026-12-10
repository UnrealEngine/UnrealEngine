// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decals/DecalRendering.h"
#include "ShowFlags/PrimitiveShowFlags.h"
#include "ShowFlags/ViewModeShowFlags.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ShowFlags/EditorShowFlags.h"

#include "CompositionLighting/PostProcessAmbientOcclusion.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DBufferTextures.h"
#include "Decals/DecalRenderingCommon.h"
#include "HAL/IConsoleManager.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "MeshDrawCommands.h"
#include "MeshPassProcessor.h"
#include "RayTracing/RaytracingOptions.h"
#include "RendererUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/CustomRenderPass.h"
#include "RenderUtils.h"
#include "RHICommandList.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SceneRenderTargetParameters.h"
#include "SceneTextureParameters.h"
#include "SceneTextures.h"
#include "SceneTexturesConfig.h"
#include "SceneUniformBuffer.h"
#include "SceneView.h"
#include "SceneViewState.h"
#include "ShaderParameterMacros.h"
#include "Stats/Stats.h"
#include "Substrate/Substrate.h"
#include "SystemTextures.h"
#include "VariableRateShadingImageManager.h"
#include "VelocityRendering.h"

// Projected decals draw in the mesh decal passes now, there is no per-decal stencil pre-pass anymore.
static float GDecalStencilSizeThreshold_Deprecated = 0.1f;
static FAutoConsoleVariableRef CVarStencilSizeThreshold(
	FCVarDeprecationArgs{ TEXT("6.0") },
	TEXT("r.Decal.StencilSizeThreshold"),
	GDecalStencilSizeThreshold_Deprecated,
	TEXT("Deprecated, has no effect. Projected decals draw in the mesh decal passes without a per-decal stencil pre-pass."),
	ECVF_Default
);

static TAutoConsoleVariable<float> CVarDBufferDecalNormalReprojectionThresholdLow(
	TEXT("r.Decal.NormalReprojectionThresholdLow"),
	0.990f,
	TEXT("When reading the normal from a SceneTexture node in a DBuffer decal shader, ")
	TEXT("the normal is a mix of the geometry normal (extracted from the depth buffer) and the normal from the reprojected ")
	TEXT("previous frame. When the dot product of the geometry and reprojected normal is below the r.Decal.NormalReprojectionThresholdLow, ")
	TEXT("the geometry normal is used. When that value is above r.Decal.NormalReprojectionThresholdHigh, the reprojected ")
	TEXT("normal is used. Otherwise it uses a lerp between them."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarDBufferDecalNormalReprojectionThresholdHigh(
	TEXT("r.Decal.NormalReprojectionThresholdHigh"),
	0.995f,
	TEXT("When reading the normal from a SceneTexture node in a DBuffer decal shader, ")
	TEXT("the normal is a mix of the geometry normal (extracted from the depth buffer) and the normal from the reprojected ")
	TEXT("previous frame. When the dot product of the geometry and reprojected normal is below the r.Decal.NormalReprojectionThresholdLow, ")
	TEXT("the geometry normal is used. When that value is above r.Decal.NormalReprojectionThresholdHigh, the reprojected ")
	TEXT("normal is used. Otherwise it uses a lerp between them."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<bool> CVarDBufferDecalNormalReprojectionEnabled(
	TEXT("r.Decal.NormalReprojectionEnabled"),
	false,
	TEXT("If true, normal reprojection from the previous frame is allowed in SceneTexture nodes on DBuffer decals, provided that motion ")
	TEXT("in depth prepass is enabled as well (r.VelocityOutputPass=0). Otherwise the fallback is the normal extracted from the depth buffer."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarParallelMeshDecal(
	TEXT("r.ParallelMeshDecal"),
	1,
	TEXT("Toggles parallel mesh decal rendering. Parallel rendering must be enabled for this to have an effect."),
	ECVF_RenderThreadSafe
);

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FDecalPassUniformParameters, )
	SHADER_PARAMETER_STRUCT(FSceneTextureUniformParameters, SceneTextures)
	SHADER_PARAMETER_STRUCT(FSubstratePublicParameters, SubstratePublic)
	SHADER_PARAMETER_RDG_UNIFORM_BLOCK(float4, EyeAdaptationBuffer, 2)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FDecalPassUniformParameters, "DecalPass", SceneTextures);

/**
 * DBuffer normal reprojection parameters. Shaders read them as DeferredDecal (DBufferNormalReprojection.ush, included by
 * MaterialTemplate.ush), a name that stays because changing it would recompile every material shader.
 */
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FDecalNormalReprojectionUniformParameters, )
	SHADER_PARAMETER_TEXTURE(Texture2D, PreviousFrameNormal)
	SHADER_PARAMETER(int32, NormalReprojectionEnabled)
	SHADER_PARAMETER(float, NormalReprojectionThresholdLow)
	SHADER_PARAMETER(float, NormalReprojectionThresholdHigh)
	SHADER_PARAMETER(float, NormalReprojectionThresholdScaleHelper)
	SHADER_PARAMETER(FVector2f, NormalReprojectionJitter)
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_STATIC_UNIFORM_BUFFER_SLOT(DeferredDecals);
IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FDecalNormalReprojectionUniformParameters, "DeferredDecal", DeferredDecals);

BEGIN_SHADER_PARAMETER_STRUCT(FDecalPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_STRUCT_REF(FDecalNormalReprojectionUniformParameters, DecalNormalReprojection)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FDecalPassUniformParameters, DecalPass)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

/** What the mesh decal passes of one render stage bind, shared by the render target modes of the stage. */
struct FDecalPassTextures
{
	TRDGUniformBufferRef<FDecalPassUniformParameters> DecalPassUniformBuffer = nullptr;

	// Potential render targets for the decal pass.
	FRDGTextureMSAA Depth;
	FRDGTextureRef Color = nullptr;
	FRDGTextureRef ScreenSpaceAO = nullptr;
	FRDGTextureRef GBufferA = nullptr;
	FRDGTextureRef GBufferB = nullptr;
	FRDGTextureRef GBufferC = nullptr;
	FDBufferTextures* DBufferTextures = nullptr;
};

bool AreDecalsEnabled(const FViewInfo& View)
{
	const FSceneViewFamily& ViewFamily = *View.Family;
	return ViewFamily.EngineShowFlags.As<FPrimitiveShowFlags>().Decals && !ViewFamily.EngineShowFlags.As<FVisualizeShowFlags>().VisualizeLightCulling && !ViewFamily.EngineShowFlags.As<FEditorShowFlags>().HitProxies &&
		(!View.CustomRenderPass || View.CustomRenderPass->GetRenderMode() == FCustomRenderPassBase::ERenderMode::DepthAndBasePass);
}

bool IsDBufferEnabled(const FSceneViewFamily& ViewFamily, EShaderPlatform ShaderPlatform)
{
	return IsUsingDBuffers(ShaderPlatform) && !ViewFamily.EngineShowFlags.As<FViewModeShowFlags>().ShaderComplexity;
}

bool IsDecalStageEnabled(const FViewInfo& View, EDecalRenderStage DecalRenderStage)
{
	if (!AreDecalsEnabled(View) || HasRayTracedOverlay(*View.Family))
	{
		return false;
	}

	const EShaderPlatform ShaderPlatform = View.GetShaderPlatform();
	const bool bDBufferEnabled = IsDBufferEnabled(*View.Family, ShaderPlatform);

	switch (DecalRenderStage)
	{
	case EDecalRenderStage::BeforeBasePass:
	case EDecalRenderStage::Emissive:
		return bDBufferEnabled;
	case EDecalRenderStage::BeforeLighting:
		return !bDBufferEnabled && IsUsingGBuffers(ShaderPlatform);
	case EDecalRenderStage::AmbientOcclusion:
		return true;
	default:
		return false;
	}
}

static const TCHAR* GetDecalRenderStageName(EDecalRenderStage InDecalRenderStage)
{
	switch (InDecalRenderStage)
	{
	case EDecalRenderStage::BeforeBasePass: return TEXT("BeforeBasePass");
	case EDecalRenderStage::BeforeLighting: return TEXT("BeforeLighting");
	case EDecalRenderStage::Mobile: return TEXT("Mobile");
	case EDecalRenderStage::MobileBeforeLighting: return TEXT("MobileBeforeLighting");
	case EDecalRenderStage::Emissive: return TEXT("Emissive");
	case EDecalRenderStage::AmbientOcclusion: return TEXT("AmbientOcclusion");
	}
	return TEXT("<UNKNOWN>");
}

/** Render target modes a decal render stage draws to, one mesh decal pass each (DecalRendering::GetMeshPassType). */
static TConstArrayView<EDecalRenderTargetMode> GetDecalStageRenderTargetModes(EDecalRenderStage InDecalRenderStage)
{
	static const EDecalRenderTargetMode DBufferModes[] = { EDecalRenderTargetMode::DBuffer };
	static const EDecalRenderTargetMode GBufferModes[] = { EDecalRenderTargetMode::SceneColorAndGBuffer, EDecalRenderTargetMode::SceneColorAndGBufferNoNormal };
	static const EDecalRenderTargetMode SceneColorModes[] = { EDecalRenderTargetMode::SceneColor };
	static const EDecalRenderTargetMode AmbientOcclusionModes[] = { EDecalRenderTargetMode::AmbientOcclusion };

	switch (InDecalRenderStage)
	{
	case EDecalRenderStage::BeforeBasePass:
		return DBufferModes;

	case EDecalRenderStage::BeforeLighting:
	case EDecalRenderStage::MobileBeforeLighting:
		return GBufferModes;

	case EDecalRenderStage::Mobile:
	case EDecalRenderStage::Emissive:
		return SceneColorModes;

	case EDecalRenderStage::AmbientOcclusion:
		return AmbientOcclusionModes;

	default:
		return {};
	}
}

bool HasAnyDecalDraws(EDecalRenderStage DecalRenderStage, const FViewInfo& View)
{
	for (const EDecalRenderTargetMode RenderTargetMode : GetDecalStageRenderTargetModes(DecalRenderStage))
	{
		if (HasAnyDraw(View.ParallelMeshDrawCommandPasses[DecalRendering::GetMeshPassType(RenderTargetMode)]))
		{
			return true;
		}
	}
	return false;
}

static FDecalPassTextures GetDecalPassTextures(
	FRDGBuilder& GraphBuilder,
	FViewInfo const& InView,
	FSceneTextures const& InSceneTextures,
	FDBufferTextures* InDBufferTextures,
	EDecalRenderStage InDecalRenderStage,
	FRDGTextureRef InScreenSpaceAO)
{
	FDecalPassTextures PassTextures;

	FDecalPassUniformParameters* Parameters = GraphBuilder.AllocParameters<FDecalPassUniformParameters>();
	const ESceneTextureSetupMode TextureReadAccess = ESceneTextureSetupMode::GBufferA | ESceneTextureSetupMode::SceneDepth | ESceneTextureSetupMode::CustomDepth;

	SetupSceneTextureUniformParameters(GraphBuilder, &InSceneTextures, InView.FeatureLevel, TextureReadAccess, Parameters->SceneTextures);
	Parameters->EyeAdaptationBuffer = GraphBuilder.CreateSRV(GetEyeAdaptationBuffer(GraphBuilder, InView));

	// When using SubstrateDbufferPass, the DBuffer are rendered after the BasePass. In this case, the toplayer data can be piped to the DBuffer base pass for normal reading.
	if (InDecalRenderStage == EDecalRenderStage::Emissive || (InDecalRenderStage == EDecalRenderStage::BeforeBasePass && Substrate::IsDBufferPassEnabled(InView.GetShaderPlatform())))
	{
		Substrate::BindSubstratePublicGlobalUniformParameters(GraphBuilder, InSceneTextures.SubstrateSceneData.Get(), Parameters->SubstratePublic);
	}
	else
	{
		Substrate::BindSubstratePublicGlobalUniformParameters(GraphBuilder, nullptr, Parameters->SubstratePublic); // nullptr for default
	}
	PassTextures.DecalPassUniformBuffer = GraphBuilder.CreateUniformBuffer(Parameters);

	PassTextures.Depth = InSceneTextures.Depth;
	PassTextures.Color = InSceneTextures.Color.Target;
	PassTextures.ScreenSpaceAO = InScreenSpaceAO;

	// Mobile deferred renderer does not use dbuffer
	if (InView.GetFeatureLevel() > ERHIFeatureLevel::ES3_1)
	{
		PassTextures.GBufferA = InSceneTextures.GBufferA;
		PassTextures.GBufferB = InSceneTextures.GBufferB;
		PassTextures.GBufferC = InSceneTextures.GBufferC;
	}

	PassTextures.DBufferTextures = InDBufferTextures;

	return PassTextures;
}

void GetDecalRenderTargetsInfo(
	const FSceneTexturesConfig& Config,
	EDecalRenderTargetMode RenderTargetMode,
	FGraphicsPipelineRenderTargetsInfo& RenderTargetsInfo)
{
	const FGBufferBindings& Bindings = Config.GBufferBindings[GBL_Default];
	switch (RenderTargetMode)
	{
	case EDecalRenderTargetMode::SceneColorAndGBuffer:
		AddRenderTargetInfo(Config.ColorFormat, Config.ColorCreateFlags, RenderTargetsInfo);
		AddRenderTargetInfo(Bindings.GBufferA.Format, Bindings.GBufferA.Flags, RenderTargetsInfo);
		AddRenderTargetInfo(Bindings.GBufferB.Format, Bindings.GBufferB.Flags, RenderTargetsInfo);
		AddRenderTargetInfo(Bindings.GBufferC.Format, Bindings.GBufferC.Flags, RenderTargetsInfo);
		break;
	case EDecalRenderTargetMode::SceneColorAndGBufferNoNormal:
		AddRenderTargetInfo(Config.ColorFormat, Config.ColorCreateFlags, RenderTargetsInfo);
		AddRenderTargetInfo(Bindings.GBufferB.Format, Bindings.GBufferB.Flags, RenderTargetsInfo);
		AddRenderTargetInfo(Bindings.GBufferC.Format, Bindings.GBufferC.Flags, RenderTargetsInfo);
		break;
	case EDecalRenderTargetMode::SceneColor:
		AddRenderTargetInfo(Config.ColorFormat, Config.ColorCreateFlags, RenderTargetsInfo);
		break;

	case EDecalRenderTargetMode::DBuffer:
	{
		const FDBufferTexturesDesc DBufferTexturesDesc = GetDBufferTexturesDesc(Config.Extent, Config.ShaderPlatform);

		AddRenderTargetInfo(DBufferTexturesDesc.DBufferADesc.Format, DBufferTexturesDesc.DBufferADesc.Flags, RenderTargetsInfo);
		AddRenderTargetInfo(DBufferTexturesDesc.DBufferBDesc.Format, DBufferTexturesDesc.DBufferBDesc.Flags, RenderTargetsInfo);
		AddRenderTargetInfo(DBufferTexturesDesc.DBufferCDesc.Format, DBufferTexturesDesc.DBufferCDesc.Flags, RenderTargetsInfo);

		if (DBufferTexturesDesc.DBufferMaskDesc.Format != PF_Unknown)
		{
			AddRenderTargetInfo(DBufferTexturesDesc.DBufferMaskDesc.Format, DBufferTexturesDesc.DBufferMaskDesc.Flags, RenderTargetsInfo);
		}
		break;
	}
	case EDecalRenderTargetMode::AmbientOcclusion:
	{
		const FRDGTextureDesc AOTextureDesc = GetScreenSpaceAOTextureDesc(Config.FeatureLevel, Config.Extent);
		AddRenderTargetInfo(AOTextureDesc.Format, AOTextureDesc.Flags, RenderTargetsInfo);
		break;
	}

	default:
		checkNoEntry();
	}

	if (Config.bRequiresDepthAux)
	{
		switch (RenderTargetMode)
		{
		case EDecalRenderTargetMode::SceneColorAndGBuffer:
		case EDecalRenderTargetMode::SceneColorAndGBufferNoNormal:
		case EDecalRenderTargetMode::SceneColor:
			AddRenderTargetInfo(Config.bPreciseDepthAux ? PF_R32_FLOAT : PF_R16F, TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_InputAttachmentRead, RenderTargetsInfo);
		};
	}
	if (Config.bCustomResolveSubpass)
	{
		// resolve target as an additional color attachment
		AddRenderTargetInfo(IsAndroidPlatform(Config.ShaderPlatform) ? PF_R8G8B8A8 : PF_B8G8R8A8, TexCreate_RenderTargetable | TexCreate_ShaderResource, RenderTargetsInfo);
	}

	RenderTargetsInfo.NumSamples = Config.NumSamples;

	SetupDepthStencilInfo(PF_DepthStencil, Config.DepthCreateFlags, ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthRead_StencilWrite, RenderTargetsInfo);
}

static TUniformBufferRef<FDecalNormalReprojectionUniformParameters> CreateDecalNormalReprojectionUniformBuffer(FViewInfo const& InView)
{
	const bool bIsMotionInDepth = FVelocityRendering::DepthPassCanOutputVelocity(InView.GetFeatureLevel());
	// if we have early motion vectors (bIsMotionInDepth) and the cvar is enabled and we actually have a buffer from the previous frame (InView.PrevViewInfo.GBufferA.IsValid())
	const bool bIsNormalReprojectionEnabled = (bIsMotionInDepth && CVarDBufferDecalNormalReprojectionEnabled.GetValueOnRenderThread() && InView.PrevViewInfo.GBufferA.IsValid());

	FDecalNormalReprojectionUniformParameters UniformParameters;
	UniformParameters.NormalReprojectionThresholdLow  = CVarDBufferDecalNormalReprojectionThresholdLow .GetValueOnRenderThread();
	UniformParameters.NormalReprojectionThresholdHigh = CVarDBufferDecalNormalReprojectionThresholdHigh.GetValueOnRenderThread();
	UniformParameters.NormalReprojectionEnabled = bIsNormalReprojectionEnabled ? 1 : 0;

	// the algorithm is:
	//    value = (dot - low)/(high - low)
	// so calculate the divide in the helper to turn the math into:
	//    helper = 1.0f/(high - low)
	//    value = (dot - low)*helper;
	// also check for the case where high <= low.
	float Denom = FMath::Max(UniformParameters.NormalReprojectionThresholdHigh - UniformParameters.NormalReprojectionThresholdLow,1e-4f);
	UniformParameters.NormalReprojectionThresholdScaleHelper = 1.0f / Denom;

	UniformParameters.PreviousFrameNormal = (bIsNormalReprojectionEnabled) ? InView.PrevViewInfo.GBufferA->GetRHI() : GSystemTextures.BlackDummy->GetRHI();

	UniformParameters.NormalReprojectionJitter = FVector2f(InView.PrevViewInfo.ViewMatrices.GetTemporalAAJitter());

	return TUniformBufferRef<FDecalNormalReprojectionUniformParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_SingleFrame);
}

static void GetDecalPassParameters(
	FRDGBuilder& GraphBuilder,
	FViewInfo const& InView,
	FDecalPassTextures const& InTextures,
	EDecalRenderTargetMode InRenderTargetMode,
	FDecalPassParameters& OutPassParameters)
{
	OutPassParameters.View = InView.GetShaderParameters();
	OutPassParameters.Scene = InView.GetSceneUniforms().GetBuffer(GraphBuilder);
	OutPassParameters.DecalNormalReprojection = CreateDecalNormalReprojectionUniformBuffer(InView);
	OutPassParameters.DecalPass = InTextures.DecalPassUniformBuffer;

	FRDGTextureRef DepthTexture = InTextures.Depth.Target;

	FRenderTargetBindingSlots& RenderTargets = OutPassParameters.RenderTargets;
	RenderTargets.ShadingRateTexture = GVRSImageManager.GetVariableRateShadingImage(GraphBuilder, InView, FVariableRateShadingImageManager::EVRSPassType::Decals);
	RenderTargets.MultiViewCount = InView.GetMultiViewCount();
	uint32 ColorTargetIndex = 0;

	const auto AddColorTarget = [&RenderTargets, &ColorTargetIndex](FRDGTextureRef Texture, ERenderTargetLoadAction LoadAction = ERenderTargetLoadAction::ELoad, FRDGTextureRef TextureArray = nullptr, bool bIsMobileMultiView = false)
	{
		if (bIsMobileMultiView)
		{
			checkf(TextureArray, TEXT("Attempting to bind decal render targets, but the texture array is null."));
			RenderTargets[ColorTargetIndex++] = FRenderTargetBinding(TextureArray, LoadAction);
		}
		else
		{
			checkf(Texture, TEXT("Attempting to bind decal render targets, but the texture is null."));
			RenderTargets[ColorTargetIndex++] = FRenderTargetBinding(Texture, LoadAction);
		}
	};

	switch (InRenderTargetMode)
	{
	case EDecalRenderTargetMode::SceneColorAndGBuffer:
		AddColorTarget(InTextures.Color);
		AddColorTarget(InTextures.GBufferA);
		AddColorTarget(InTextures.GBufferB);
		AddColorTarget(InTextures.GBufferC);
		break;
	case EDecalRenderTargetMode::SceneColorAndGBufferNoNormal:
		AddColorTarget(InTextures.Color);
		AddColorTarget(InTextures.GBufferB);
		AddColorTarget(InTextures.GBufferC);
		break;
	case EDecalRenderTargetMode::SceneColor:
		AddColorTarget(InTextures.Color);
		break;

	case EDecalRenderTargetMode::DBuffer:
	{
		check(InTextures.DBufferTextures);

		FDBufferTextures& DBufferTextures = *InTextures.DBufferTextures;

		const bool bUseTextureArrays = InView.UsesMobileMultiViewShaders();
		const ERenderTargetLoadAction LoadAction = (bUseTextureArrays ? DBufferTextures.bDBufferTexArrayProduced : DBufferTextures.bDBufferProduced)
			? ERenderTargetLoadAction::ELoad
			: ERenderTargetLoadAction::EClear;

		if (bUseTextureArrays)
		{
			if (DBufferTextures.DBufferATexArray)
			{
				DBufferTextures.bDBufferTexArrayProduced = true;
			}
		}
		else
		{
			if (DBufferTextures.DBufferA)
			{
				DBufferTextures.bDBufferProduced = true;
			}
		}

		AddColorTarget(DBufferTextures.DBufferA, LoadAction, DBufferTextures.DBufferATexArray, bUseTextureArrays);
		AddColorTarget(DBufferTextures.DBufferB, LoadAction, DBufferTextures.DBufferBTexArray, bUseTextureArrays);
		AddColorTarget(DBufferTextures.DBufferC, LoadAction, DBufferTextures.DBufferCTexArray, bUseTextureArrays);

		const EDecalDBufferMaskTechnique DBufferMaskTechnique = GetDBufferMaskTechnique(InView.Family->GetShaderPlatform());
		if (DBufferMaskTechnique == EDecalDBufferMaskTechnique::PerPixel)
		{
			AddColorTarget(DBufferTextures.DBufferMask, LoadAction);
		}

		// D-Buffer always uses the resolved depth; no MSAA.
		DepthTexture = InTextures.Depth.Resolve;
		break;
	}
	case EDecalRenderTargetMode::AmbientOcclusion:
	{
		AddColorTarget(InTextures.ScreenSpaceAO);
		break;
	}

	default:
		checkNoEntry();
	}

	RenderTargets.DepthStencil = FDepthStencilBinding(
		DepthTexture,
		ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthRead_StencilWrite);
}

/** Draws the mesh decal pass of one render target mode. */
static void DrawDecalMeshCommands(
	FRDGBuilder& GraphBuilder,
	FScene const& InScene,
	FViewInfo& InView,
	FDecalPassTextures const& InDecalPassTextures,
	EDecalRenderTargetMode InRenderTargetMode)
{
	FDecalPassParameters* PassParameters = GraphBuilder.AllocParameters<FDecalPassParameters>();
	GetDecalPassParameters(GraphBuilder, InView, InDecalPassTextures, InRenderTargetMode, *PassParameters);

	const EMeshPass::Type DecalMeshPassType = DecalRendering::GetMeshPassType(InRenderTargetMode);
	FParallelMeshDrawCommandPass* Pass = InView.ParallelMeshDrawCommandPasses[DecalMeshPassType];
	if (!HasAnyDraw(Pass))
	{
		return;
	}

	const bool bRenderInParallel = GRHICommandList.UseParallelAlgorithms() && CVarParallelMeshDecal.GetValueOnRenderThread() == 1;

	Pass->BuildRenderingCommands(GraphBuilder, InScene.GPUScene, PassParameters->InstanceCullingDrawParams);

	if (bRenderInParallel)
	{
		// Make sure we are not clearing any render targets via the pass parameters (otherwise it might be cleared multiple times)
		for (FRenderTargetBinding& RenderTarget : PassParameters->RenderTargets.Output)
		{
			if (RenderTarget.GetLoadAction() == ERenderTargetLoadAction::EClear)
			{
				AddClearRenderTargetPass(GraphBuilder, RenderTarget.GetTexture());
				RenderTarget.SetLoadAction(ERenderTargetLoadAction::ELoad);
			}
		}

		GraphBuilder.AddDispatchPass(
			RDG_EVENT_NAME("MeshDecals: %s", GetMeshPassName(DecalMeshPassType)),
			PassParameters,
			ERDGPassFlags::Raster,
			[Pass, PassParameters](FRDGDispatchPassBuilder& DispatchPassBuilder)
			{
				Pass->Dispatch(DispatchPassBuilder, &PassParameters->InstanceCullingDrawParams);
			});
	}
	else
	{
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("MeshDecals: %s", GetMeshPassName(DecalMeshPassType)),
			PassParameters,
			ERDGPassFlags::Raster,
			[&InView, Pass, PassParameters](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FSceneRenderer::SetStereoViewport(RHICmdList, InView, 1.0f);
				Pass->Draw(RHICmdList, &PassParameters->InstanceCullingDrawParams);
			});
	}
}

void AddDecalPass(
	FRDGBuilder& GraphBuilder,
	FViewInfo& InView,
	FSceneTextures const& InSceneTextures,
	FDBufferTextures* InDBufferTextures,
	EDecalRenderStage InDecalRenderStage,
	FRDGTextureRef InScreenSpaceAO)
{
	check(InSceneTextures.Depth.IsValid());
	check(InDecalRenderStage != EDecalRenderStage::BeforeBasePass || InDBufferTextures);

	FSceneViewFamily const& ViewFamily = *InView.Family;

	// The debug view mode pass replaces the decal passes, its complexity modes draw the decals themselves.
	if (!ViewFamily.EngineShowFlags.As<FPrimitiveShowFlags>().Decals || ViewFamily.UseDebugViewPS())
	{
		return;
	}

	FScene const& Scene = *static_cast<FScene const*>(ViewFamily.Scene);
	const EShaderPlatform ShaderPlatform = InView.GetShaderPlatform();

	checkf(InDecalRenderStage != EDecalRenderStage::AmbientOcclusion || InScreenSpaceAO, TEXT("Attepting to render AO decals without SSAO having emitted a valid render target."));
	checkf(InDecalRenderStage != EDecalRenderStage::BeforeBasePass || IsUsingDBuffers(ShaderPlatform), TEXT("Only DBuffer decals are supported before the base pass."));

	// Substrate only supports DBuffer, SceneColor and AO decals, unless its GBuffer is blendable.
	const bool bStageSupported = InDecalRenderStage != EDecalRenderStage::BeforeLighting
		|| !Substrate::IsSubstrateEnabled()
		|| Substrate::IsSubstrateBlendableGBufferEnabled(ShaderPlatform);

	// Projected decals are primitives drawn by the mesh decal mesh processor, in the same passes as mesh decals.
	if (bStageSupported && HasAnyDecalDraws(InDecalRenderStage, InView))
	{
		RDG_EVENT_SCOPE(GraphBuilder, "Decals %s", GetDecalRenderStageName(InDecalRenderStage));
		QUICK_SCOPE_CYCLE_COUNTER(STAT_FSceneRenderer_RenderMeshDecals);

		const FDecalPassTextures PassTextures = GetDecalPassTextures(GraphBuilder, InView, InSceneTextures, InDBufferTextures, InDecalRenderStage, InScreenSpaceAO);
		for (const EDecalRenderTargetMode RenderTargetMode : GetDecalStageRenderTargetModes(InDecalRenderStage))
		{
			DrawDecalMeshCommands(GraphBuilder, Scene, InView, PassTextures, RenderTargetMode);
		}
	}

	// Last D-Buffer pass in the frame decodes the write mask (if supported and decals were rendered).
	const EDecalDBufferMaskTechnique DBufferMaskTechnique = GetDBufferMaskTechnique(ShaderPlatform);
	if (DBufferMaskTechnique == EDecalDBufferMaskTechnique::WriteMask &&
		InDecalRenderStage == EDecalRenderStage::BeforeBasePass &&
		InDBufferTextures->IsValid() &&
		InView.IsLastInFamily())
	{
		// Combine DBuffer RTWriteMasks; will end up in one texture we can load from in the base pass PS and decide whether to do the actual work or not.
		FRDGTextureRef Textures[] = { InDBufferTextures->DBufferA, InDBufferTextures->DBufferB, InDBufferTextures->DBufferC };
		FRenderTargetWriteMask::Decode(GraphBuilder, InView.ShaderMap, MakeArrayView(Textures), InDBufferTextures->DBufferMask, GFastVRamConfig.DBufferMask, TEXT("DBufferMaskCombine"));
	}
}

void ExtractNormalsForNextFrameReprojection(FRDGBuilder& GraphBuilder, const FSceneTextures& SceneTextures, const TArray<FViewInfo>& Views)
{
	// save the previous frame if early motion vectors are enabled and normal reprojection is enabled, so there should be no cost if these options are off
	const bool bIsNormalReprojectionEnabled = CVarDBufferDecalNormalReprojectionEnabled.GetValueOnRenderThread();

	if (bIsNormalReprojectionEnabled)
	{
		for (int32 Index = 0; Index < Views.Num(); Index++)
		{
			if (FVelocityRendering::DepthPassCanOutputVelocity(Views[Index].GetFeatureLevel()))
			{
				if (Views[Index].bStatePrevViewInfoIsReadOnly == false)
				{
					GraphBuilder.QueueTextureExtraction(SceneTextures.GBufferA, &Views[Index].ViewState->PrevFrameViewInfo.GBufferA);
				}
			}
		}
	}
}
