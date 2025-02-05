// Copyright Epic Games, Inc. All Rights Reserved.

#include "FirstPersonSelfShadow.h"
#include "LightSceneProxy.h"
#include "SceneTextures.h"
#include "../LightRendering.h"
#include "../ShadowRendering.h"
#include "RenderGraphUtils.h"
#include "ScreenPass.h"

// Stencil value used to tag first person pixels in downsampled depth-stencil buffer.
static const uint8 FirstPersonSelfShadowStencilRef = 1u;

static TAutoConsoleVariable<int32> CVarFirstPersonSelfShadows(
	TEXT("r.FirstPerson.SelfShadow"),
	1,
	TEXT("Enables self shadows for first person primitives. Self shadows are achieved with HZB screen space traces."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarFirstPersonSelfShadowsCheckerboardMode(
	TEXT("r.FirstPerson.SelfShadow.DownsampleCheckerboardMode"),
	2,
	TEXT("Controls how to downsample depth and normals for first person self shadows. 0: always pick closest depth, 1: always pick farthest depth, 2: alternate closest/farthest in a checkerboard pattern."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarFirstPersonSelfShadowMaxTraceDistance(
	TEXT("r.FirstPerson.SelfShadow.MaxTraceDistance"),
	100.0f,
	TEXT("Maximum world space trace distance for shadow rays."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarFirstPersonSelfShadowsMaxIterations(
	TEXT("r.FirstPerson.SelfShadow.MaxHZBTraceIterations"),
	512,
	TEXT("Maximum number of HZB traversal iterations during the first person self shadow screen trace. Lowering this number can improve performance at the cost of potential shadow artifacts."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarFirstPersonSelfShadowsRelativeDepthThickness(
	TEXT("r.FirstPerson.SelfShadow.RelativeDepthThickness"),
	0.2f,
	TEXT("Relative depth thickness behind which a screen space tracing hit is ignored."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarFirstPersonSelfShadowsMinimumHZBTraceOccupancy(
	TEXT("r.FirstPerson.SelfShadow.MinimumHZBTraceOccupancy"),
	0,
	TEXT("Minimum wave thread occupancy below which HZB tracing is aborted. Setting this to a value higher than 0 can improve performance at the cost of potential shadow artifacts."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarFirstPersonSelfShadowsBilateralFilterDepthThreshold(
	TEXT("r.FirstPerson.SelfShadow.BilateralFilterDepthThreshold"),
	0.01f,
	TEXT("Scale applied to depth differences used to weigh sample contributions when filtering and upsampling first person self shadows. A higher value makes the result softer but may lead to leaking of light/shadow across geometric edges."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarFirstPersonSelfShadowsRawFullResolution(
	TEXT("r.FirstPerson.SelfShadow.RawFullResolution"),
	0,
	TEXT("Runs first person self shadows at full resolution and without filtering, resulting in pixel perfect shadows. This mostly serves as a ground truth to compare the half-resolution shadow to."),
	ECVF_RenderThreadSafe);

enum class EFPLightSourceShape
{
	Directional,
	Point,
	Rect,

	MAX
};

class FFirstPersonSelfShadowInputsDownsamplePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FFirstPersonSelfShadowInputsDownsamplePS);
	SHADER_USE_PARAMETER_STRUCT(FFirstPersonSelfShadowInputsDownsamplePS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
		SHADER_PARAMETER(uint32, CheckerboardMode)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return HasFirstPersonGBufferBit(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FFirstPersonSelfShadowInputsDownsamplePS, "/Engine/Private/FirstPersonSelfShadow.usf", "FirstPersonSelfShadowDownsamplePS", SF_Pixel);

class FFirstPersonSelfShadowTracingPS : public FGlobalShader
{
	DECLARE_SHADER_TYPE(FFirstPersonSelfShadowTracingPS, Global)
	SHADER_USE_PARAMETER_STRUCT(FFirstPersonSelfShadowTracingPS, FGlobalShader);

	class FSourceShapeDim : SHADER_PERMUTATION_ENUM_CLASS("LIGHT_SOURCE_SHAPE", EFPLightSourceShape);
	class FRawFullResolution : SHADER_PERMUTATION_BOOL("RAW_FULL_RESOLUTION_FP_SELF_SHADOWS");
	using FPermutationDomain = TShaderPermutationDomain<FSourceShapeDim, FRawFullResolution>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FDeferredLightUniformStruct, DeferredLight)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, DownsampledInputsTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, DownsampledDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ClosestHZBTexture)
		SHADER_PARAMETER(FVector2f, HZBBaseTexelSize)
		SHADER_PARAMETER(FVector4f, HZBUVToScreenUVScaleBias)
		SHADER_PARAMETER(FVector4f, HZBUvFactorAndInvFactor)
		SHADER_PARAMETER(float, HZBMaxTraceDistance)
		SHADER_PARAMETER(float, HZBMaxIterations)
		SHADER_PARAMETER(float, HZBRelativeDepthThickness)
		SHADER_PARAMETER(uint32, HZBMinimumTracingThreadOccupancy)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

public:

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return HasFirstPersonGBufferBit(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FFirstPersonSelfShadowTracingPS, "/Engine/Private/FirstPersonSelfShadow.usf", "FirstPersonSelfShadowTracePS", SF_Pixel);


class FFirstPersonSelfShadowBlurPS : public FGlobalShader
{
	DECLARE_SHADER_TYPE(FFirstPersonSelfShadowBlurPS, Global)
	SHADER_USE_PARAMETER_STRUCT(FFirstPersonSelfShadowBlurPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputsTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, DepthTexture)
		SHADER_PARAMETER(float, InvDepthThreshold)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

public:

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return HasFirstPersonGBufferBit(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FFirstPersonSelfShadowBlurPS, "/Engine/Private/FirstPersonSelfShadow.usf", "FirstPersonSelfShadowBlurPS", SF_Pixel);


class FFirstPersonSelfShadowUpsamplePS : public FGlobalShader
{
	DECLARE_SHADER_TYPE(FFirstPersonSelfShadowUpsamplePS, Global)
	SHADER_USE_PARAMETER_STRUCT(FFirstPersonSelfShadowUpsamplePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, DownsampledDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, ShadowFactorsTexture)
		SHADER_PARAMETER(FVector2f, DownsampledInvBufferSize)
		SHADER_PARAMETER(float, InvDepthThreshold)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

public:

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return HasFirstPersonGBufferBit(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FFirstPersonSelfShadowUpsamplePS, "/Engine/Private/FirstPersonSelfShadow.usf", "FirstPersonSelfShadowUpsamplePS", SF_Pixel);


bool ShouldRenderFirstPersonSelfShadow(const FSceneViewFamily& ViewFamily)
{
	return ViewFamily.EngineShowFlags.DirectLighting
		&& CVarFirstPersonSelfShadows.GetValueOnRenderThread() != 0 
		&& HasFirstPersonGBufferBit(ViewFamily.GetShaderPlatform());
}

bool ShouldRenderFirstPersonSelfShadowForLight(const FSceneViewFamily& ViewFamily, const FLightSceneInfo& LightSceneInfo)
{
	// TODO: Check light for overlap with a bounding box of all first person geometry?
	// First person primitives can be expected to all be very close to one another, so lights will usually either fully affect all of them or none.
	return ShouldRenderFirstPersonSelfShadow(ViewFamily) && LightSceneInfo.Proxy->CastsFirstPersonSelfShadow();
}

FFirstPersonSelfShadowInputs CreateFirstPersonSelfShadowInputs(FRDGBuilder& GraphBuilder, const TArray<FViewInfo>& Views, const FMinimalSceneTextures& SceneTextures)
{
	FFirstPersonSelfShadowInputs Result{};
	Result.SceneTextures = &SceneTextures;

	const bool bRawFullResolution = CVarFirstPersonSelfShadowsRawFullResolution.GetValueOnRenderThread() != 0;
	if (bRawFullResolution)
	{
		// No need to downsample anything in this case; just store a pointer to the scene textures for later
		return Result;
	}

	for (int32 ViewIndex = 0, ViewCount = Views.Num(); ViewIndex < ViewCount; ++ViewIndex)
	{
		const FViewInfo& View = Views[ViewIndex];

		auto& DownsampledTextures = Result.DownsampledInputs.AddDefaulted_GetRef();
		DownsampledTextures.Resolution = GetDownscaledExtent(View.ViewRect.Size(), FIntPoint(2));
		DownsampledTextures.Normals = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(DownsampledTextures.Resolution, PF_R8G8B8A8, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("FPDownsampledNormals"));
		DownsampledTextures.DepthStencil = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(DownsampledTextures.Resolution, PF_DepthStencil, FClearValueBinding::DepthFar, TexCreate_DepthStencilTargetable | TexCreate_ShaderResource), TEXT("FPDownsampledDepthStencil"));

		// Remap cvar (closest/furthest/CB depth) to min/max/CB for the shader.
		uint32 CheckerboardMode = 0;
		switch (FMath::Clamp(CVarFirstPersonSelfShadowsCheckerboardMode.GetValueOnRenderThread(), 0, 2))
		{
		case 0: CheckerboardMode = (bool)ERHIZBuffer::IsInverted ? 1 : 0; break;
		case 1: CheckerboardMode = (bool)ERHIZBuffer::IsInverted ? 0 : 1; break;
		case 2: CheckerboardMode = 2; break;
		}

		FFirstPersonSelfShadowInputsDownsamplePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FFirstPersonSelfShadowInputsDownsamplePS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->SceneTextures = SceneTextures.UniformBuffer;
		PassParameters->Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);
		PassParameters->CheckerboardMode = CheckerboardMode;
		PassParameters->RenderTargets[0] = FRenderTargetBinding(DownsampledTextures.Normals, ERenderTargetLoadAction::EClear);
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(DownsampledTextures.DepthStencil, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::EClear, FExclusiveDepthStencil::DepthWrite_StencilWrite);

		TShaderMapRef<FFirstPersonSelfShadowInputsDownsamplePS> PixelShader(View.ShaderMap);
		TShaderMapRef<FScreenPassVS> VertexShader(View.ShaderMap);

		FRHIBlendState* BlendState = TStaticBlendState<>::GetRHI();
		FRHIDepthStencilState* DepthStencilState = TStaticDepthStencilState<true, CF_Always, true, CF_Always, SO_Keep, SO_Keep, SO_Replace, true, CF_Always, SO_Keep, SO_Keep, SO_Replace>::GetRHI();

		// Mark first person pixels with a stencil bit in the downsampled depth-stencil buffer so we can use the hardware to only do work for first person pixels.
		const FScreenPassPipelineState PipelineState(VertexShader, PixelShader, BlendState, DepthStencilState, FirstPersonSelfShadowStencilRef);

		ClearUnusedGraphResources(PixelShader, PassParameters);
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("FPSelfShadowsDownsampleDepthNormal (View: %i)", ViewIndex),
			PassParameters,
			ERDGPassFlags::Raster,
			[&View, PipelineState, PixelShader, PassParameters](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FScreenPassTextureViewport OutputViewport(PassParameters->RenderTargets.DepthStencil.GetTexture()->Desc.Extent);
				DrawScreenPass(RHICmdList, View, OutputViewport, OutputViewport, PipelineState, EScreenPassDrawFlags::None, [&](FRHICommandList&)
				{
					SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);
				});
			});
	}

	return Result;
}

void RenderFirstPersonSelfShadow(FRDGBuilder& GraphBuilder, const TArray<FViewInfo>& Views, FRDGTextureRef ScreenShadowMaskTexture, const FFirstPersonSelfShadowInputs& Inputs, const FLightSceneInfo& LightSceneInfo)
{
	check(ScreenShadowMaskTexture);
	const FLightSceneProxy* RESTRICT LightProxy = LightSceneInfo.Proxy;
	const ELightComponentType LightType = (ELightComponentType)LightProxy->GetLightType();
	const bool bIsRadial = LightType != LightType_Directional;
	const bool bRawFullResolution = CVarFirstPersonSelfShadowsRawFullResolution.GetValueOnRenderThread() != 0;
	const float InvDepthThreshold = 1.0f / FMath::Max(UE_SMALL_NUMBER, CVarFirstPersonSelfShadowsBilateralFilterDepthThreshold.GetValueOnRenderThread());

	for (int32 ViewIndex = 0, ViewCount = Views.Num(); ViewIndex < ViewCount; ++ViewIndex)
	{
		const FViewInfo& View = Views[ViewIndex];

		if (!LightSceneInfo.ShouldRenderLight(View))
		{
			continue;
		}

		const FIntPoint DownsampledResolution = !bRawFullResolution ? Inputs.DownsampledInputs[ViewIndex].Resolution : FIntPoint::ZeroValue;

		FRDGTextureRef FPShadowsTexture = nullptr;
		FRDGTextureRef FPDenoisedShadowsTexture = nullptr;
		if (!bRawFullResolution)
		{
			FPShadowsTexture = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(DownsampledResolution, PF_R8, FClearValueBinding::White, TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("FPShadows"));
			FPDenoisedShadowsTexture = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(DownsampledResolution, PF_R8, FClearValueBinding::White, TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("FPDenoisedShadows"));
		}

		auto* DeferredLightStruct = GraphBuilder.AllocParameters<FDeferredLightUniformStruct>();
		*DeferredLightStruct = GetDeferredLightParameters(View, LightSceneInfo);
		TRDGUniformBufferRef<FDeferredLightUniformStruct> DeferredLightUniformBuffer = GraphBuilder.CreateUniformBuffer(DeferredLightStruct);

		// Trace screen space rays
		{
			check(View.ClosestHZB && HasBeenProduced(View.ClosestHZB));
			const FVector2D HZBUvFactor(float(View.ViewRect.Width()) / float(2 * View.HZBMipmap0Size.X), float(View.ViewRect.Height()) / float(2 * View.HZBMipmap0Size.Y));
			const FVector4f ScreenPositionScaleBias = View.GetScreenPositionScaleBias(View.GetSceneTextures().Config.Extent, View.ViewRect);
			const FVector2f HZBUVToScreenUVScale = FVector2f(1.0f / HZBUvFactor.X, 1.0f / HZBUvFactor.Y) * FVector2f(2.0f, -2.0f) * FVector2f(ScreenPositionScaleBias.X, ScreenPositionScaleBias.Y);
			const FVector2f HZBUVToScreenUVBias = FVector2f(-1.0f, 1.0f) * FVector2f(ScreenPositionScaleBias.X, ScreenPositionScaleBias.Y) + FVector2f(ScreenPositionScaleBias.W, ScreenPositionScaleBias.Z);

			FFirstPersonSelfShadowTracingPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FFirstPersonSelfShadowTracingPS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->SceneTextures = Inputs.SceneTextures->UniformBuffer;
			PassParameters->Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);
			PassParameters->DeferredLight = DeferredLightUniformBuffer;
			PassParameters->ClosestHZBTexture = View.ClosestHZB;
			PassParameters->HZBBaseTexelSize = FVector2f(1.0f / View.ClosestHZB->Desc.Extent.X, 1.0f / View.ClosestHZB->Desc.Extent.Y);
			PassParameters->HZBUVToScreenUVScaleBias = FVector4f(HZBUVToScreenUVScale, HZBUVToScreenUVBias);
			PassParameters->HZBUvFactorAndInvFactor = FVector4f(HZBUvFactor.X, HZBUvFactor.Y, 1.0f / HZBUvFactor.X, 1.0f / HZBUvFactor.Y);
			PassParameters->HZBMaxTraceDistance = FMath::Max(0.0f, CVarFirstPersonSelfShadowMaxTraceDistance.GetValueOnRenderThread());
			PassParameters->HZBMaxIterations = FMath::Max(1.0f, CVarFirstPersonSelfShadowsMaxIterations.GetValueOnRenderThread());
			PassParameters->HZBRelativeDepthThickness = FMath::Max(UE_SMALL_NUMBER, CVarFirstPersonSelfShadowsRelativeDepthThickness.GetValueOnRenderThread());
			PassParameters->HZBMinimumTracingThreadOccupancy = FMath::Max(0, CVarFirstPersonSelfShadowsMinimumHZBTraceOccupancy.GetValueOnRenderThread());
			if (!bRawFullResolution)
			{
				PassParameters->DownsampledInputsTexture = GraphBuilder.CreateSRV(Inputs.DownsampledInputs[ViewIndex].Normals);
				PassParameters->DownsampledDepthTexture = GraphBuilder.CreateSRV(Inputs.DownsampledInputs[ViewIndex].DepthStencil);
				PassParameters->RenderTargets[0] = FRenderTargetBinding(FPShadowsTexture, ERenderTargetLoadAction::ENoAction);
				PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(Inputs.DownsampledInputs[ViewIndex].DepthStencil, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthNop_StencilRead);
			}
			else
			{
				PassParameters->DownsampledInputsTexture = nullptr;
				PassParameters->DownsampledDepthTexture = nullptr;
				PassParameters->RenderTargets[0] = FRenderTargetBinding(ScreenShadowMaskTexture, ERenderTargetLoadAction::ELoad);
			}

			FFirstPersonSelfShadowTracingPS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FFirstPersonSelfShadowTracingPS::FSourceShapeDim>(bIsRadial ? (LightProxy->IsRectLight() ? EFPLightSourceShape::Rect : EFPLightSourceShape::Point) : EFPLightSourceShape::Directional);
			PermutationVector.Set<FFirstPersonSelfShadowTracingPS::FRawFullResolution>(bRawFullResolution);
			TShaderMapRef<FFirstPersonSelfShadowTracingPS> PixelShader(View.ShaderMap, PermutationVector);
			TShaderMapRef<FScreenPassVS> VertexShader(View.ShaderMap);

			FRHIBlendState* BlendState = nullptr;
			FRHIDepthStencilState* DepthStencilState = nullptr;
			if (!bRawFullResolution)
			{
				// Default blend state, but early out on stencil such that we only process first person pixels.
				BlendState = TStaticBlendState<>::GetRHI();
				DepthStencilState = TStaticDepthStencilState<false, CF_Always, true, CF_Equal, SO_Keep, SO_Keep, SO_Keep, true, CF_Equal, SO_Keep, SO_Keep, SO_Keep>::GetRHI();
			}
			else
			{
				// Use the shadow projection blend state when running at full resolution as we directly render into the screen shadow mask texture.
				BlendState = FProjectedShadowInfo::GetBlendStateForProjection(LightSceneInfo.GetDynamicShadowMapChannel(), LightType == LightType_Directional, false, false, false);
				DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			}

			const FScreenPassPipelineState PipelineState(VertexShader, PixelShader, BlendState, DepthStencilState, FirstPersonSelfShadowStencilRef);

			ClearUnusedGraphResources(PixelShader, PassParameters);
			GraphBuilder.AddPass(
				RDG_EVENT_NAME("FirstPersonSelfShadowTracing: %s (View: %i)", *LightProxy->GetOwnerNameOrLabel(), ViewIndex),
				PassParameters,
				ERDGPassFlags::Raster,
				[&View, PipelineState, PixelShader, PassParameters](FRDGAsyncTask, FRHICommandList& RHICmdList)
				{
					FScreenPassTextureViewport OutputViewport(PassParameters->RenderTargets[0].GetTexture()->Desc.Extent);
					DrawScreenPass(RHICmdList, View, OutputViewport, OutputViewport, PipelineState, EScreenPassDrawFlags::None, [&](FRHICommandList&)
					{
						SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);
					});
				});
		}

		// Apply a 3x3 blur with some contact hardening depending on shadow caster distance. This helps with achieving a nicer upsampled shadow while still giving some small scale details.
		if (!bRawFullResolution)
		{
			FFirstPersonSelfShadowBlurPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FFirstPersonSelfShadowBlurPS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->InputsTexture = GraphBuilder.CreateSRV(FPShadowsTexture);
			PassParameters->DepthTexture = GraphBuilder.CreateSRV(Inputs.DownsampledInputs[ViewIndex].DepthStencil);
			PassParameters->InvDepthThreshold = InvDepthThreshold;
			PassParameters->RenderTargets[0] = FRenderTargetBinding(FPDenoisedShadowsTexture, ERenderTargetLoadAction::ENoAction);
			PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(Inputs.DownsampledInputs[ViewIndex].DepthStencil, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthNop_StencilRead);

			TShaderMapRef<FFirstPersonSelfShadowBlurPS> PixelShader(View.ShaderMap);
			TShaderMapRef<FScreenPassVS> VertexShader(View.ShaderMap);

			// Default blend state, but early out on stencil such that we only process first person pixels.
			FRHIBlendState* BlendState = TStaticBlendState<>::GetRHI();
			FRHIDepthStencilState* DepthStencilState = TStaticDepthStencilState<false, CF_Always, true, CF_Equal, SO_Keep, SO_Keep, SO_Keep, true, CF_Equal, SO_Keep, SO_Keep, SO_Keep>::GetRHI();

			const FScreenPassPipelineState PipelineState(VertexShader, PixelShader, BlendState, DepthStencilState, FirstPersonSelfShadowStencilRef);

			ClearUnusedGraphResources(PixelShader, PassParameters);
			GraphBuilder.AddPass(
				RDG_EVENT_NAME("FirstPersonSelfShadowBlur: %s (View: %i)", *LightProxy->GetOwnerNameOrLabel(), ViewIndex),
				PassParameters,
				ERDGPassFlags::Raster,
				[&View, PipelineState, PixelShader, PassParameters](FRDGAsyncTask, FRHICommandList& RHICmdList)
				{
					FScreenPassTextureViewport OutputViewport(PassParameters->RenderTargets.DepthStencil.GetTexture()->Desc.Extent);
					DrawScreenPass(RHICmdList, View, OutputViewport, OutputViewport, PipelineState, EScreenPassDrawFlags::None, [&](FRHICommandList&)
					{
						SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);
					});
				});
		}

		// Upsample into ScreenShadowMaskTexture
		if (!bRawFullResolution)
		{
			FFirstPersonSelfShadowUpsamplePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FFirstPersonSelfShadowUpsamplePS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->SceneTextures = Inputs.SceneTextures->UniformBuffer;
			PassParameters->Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);
			PassParameters->DownsampledDepthTexture = GraphBuilder.CreateSRV(Inputs.DownsampledInputs[ViewIndex].DepthStencil);
			PassParameters->ShadowFactorsTexture = GraphBuilder.CreateSRV(FPDenoisedShadowsTexture);
			PassParameters->DownsampledInvBufferSize = FVector2f(1.0f) / FVector2f(DownsampledResolution);
			PassParameters->InvDepthThreshold = InvDepthThreshold;
			PassParameters->RenderTargets[0] = FRenderTargetBinding(ScreenShadowMaskTexture, ERenderTargetLoadAction::ELoad);

			TShaderMapRef<FFirstPersonSelfShadowUpsamplePS> PixelShader(View.ShaderMap);
			TShaderMapRef<FScreenPassVS> VertexShader(View.ShaderMap);

			FRHIBlendState* BlendState = FProjectedShadowInfo::GetBlendStateForProjection(LightSceneInfo.GetDynamicShadowMapChannel(), LightType == LightType_Directional, false, false, false);

			AddDrawScreenPass(GraphBuilder,
				RDG_EVENT_NAME("FirstPersonSelfShadowUpsample: %s (View: %i)", *LightProxy->GetOwnerNameOrLabel(), ViewIndex),
				FScreenPassViewInfo(View),
				FScreenPassTextureViewport(ScreenShadowMaskTexture, View.ViewRect),
				FScreenPassTextureViewport(ScreenShadowMaskTexture, View.ViewRect),
				VertexShader,
				PixelShader,
				BlendState,
				PassParameters);
		}
	}
}

