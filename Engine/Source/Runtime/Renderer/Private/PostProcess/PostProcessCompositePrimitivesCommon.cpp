// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessCompositePrimitivesCommon.h"

#if UE_ENABLE_DEBUG_DRAWING 
#include "BasePassRendering.h"
#include "PixelShaderUtils.h"
#include "SceneViewState.h"

#define MIN_DEPTHTEX_UPSCALE_FACTOR 1
#define MAX_DEPTHTEX_UPSCALE_FACTOR 4
TAutoConsoleVariable<int32> CVarCompositeTemporalUpsampleDepth(
	TEXT("r.Composite.TemporalUpsampleDepth"), -1,
	TEXT("Temporal upsample factor of the depth buffer for depth testing editor primitives against, relative to the output resolution.\n")
	TEXT(" -1: auto\n")
	TEXT(" 0: disabled\n")
	TEXT(" >0: upsample factor"),
	ECVF_RenderThreadSafe);

static int32 GetCompositeTemporalUpsampleDepthFactor(FIntPoint OutputResolution)
{
	const int32 Factor = CVarCompositeTemporalUpsampleDepth.GetValueOnRenderThread();
	if (Factor >= 0)
	{
		return Factor;
	}

	const int64 NumPixels = int64(OutputResolution.X) * int64(OutputResolution.Y);
	if (NumPixels <= int64(2560 * 1440))
	{
		return 2;
	}
	else if (NumPixels <= int64(3840 * 2160))
	{
		return 1;
	}
	return 0;
}

FCompositePrimitiveView::FCompositePrimitiveView(const FViewInfo& ParentView, const FIntRect& InViewRect)
	: View(ParentView.CreateDerivedSceneView())
	, ViewRect(InViewRect)
{
}

const FCompositePrimitiveView& CreateCompositePrimitiveView(FRDGBuilder& GraphBuilder, const FViewInfo& ParentView, FIntRect ViewRect, uint32 NumMSAASamples)
{
	FCompositePrimitiveView& CompositeView = *GraphBuilder.AllocObject<FCompositePrimitiveView>(ParentView, ViewRect);
	FSceneView& View = CompositeView.View;

	if (IsTemporalAccumulationBasedMethod(View.AntiAliasingMethod))
	{
		View.ViewMatrices.HackRemoveTemporalAAProjectionJitter();
	}

	FViewUniformShaderParameters Parameters;
	ParentView.SetupDerivedViewUniformBufferParameters(View, ViewRect, ParentView.ViewState, CompositeView.PreExposure, Parameters);
	Parameters.NumSceneColorMSAASamples = NumMSAASamples;
	// Not CreateDerivedViewUniformBuffers: the composite view of a stereo eye binds the parent's instanced view like the parent does.
	FViewInfo::CreateViewUniformBuffers(View, Parameters, ParentView.GetInstancedView());

	return CompositeView;
}

class FTemporalUpsampleDepthPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTemporalUpsampleDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FTemporalUpsampleDepthPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Depth)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, PrevHistory)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, History)
		SHADER_PARAMETER(FVector2f, DepthTextureJitter)
		SHADER_PARAMETER(int32, bCameraCut)

		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, DepthSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VelocityTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, VelocitySampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PrevHistoryTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, PrevHistorySampler)

		RENDER_TARGET_BINDING_SLOTS()
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		/** 
		* Compile for all platforms that support TAA minimum.
		* Runtime only executes if a temporal upscale method is enabled.
		*/
		return SupportsGen4TAA(Parameters.Platform);
	}

	static const EPixelFormat OutputFormat = PF_R32_FLOAT;

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& InParameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(InParameters, OutEnvironment);

		/*Explicitly match PS render target output format to the desc of the texture.*/
		OutEnvironment.SetRenderTargetOutputFormat(0, OutputFormat);
	}
};

class FPopulateCompositeDepthPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FPopulateCompositeDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FPopulateCompositeDepthPS, FGlobalShader);

	class FUseMSAADimension : SHADER_PERMUTATION_BOOL("USE_MSAA");
	class FForceDebugDrawColorOutput : SHADER_PERMUTATION_BOOL("FORCE_DEBUG_DRAW_COLOR"); //Allow the option to draw out the scene color too to lower draw calls
	class FUseMetalMSAAHDRDecodeDim : SHADER_PERMUTATION_BOOL("METAL_MSAA_HDR_DECODE");
	using FPermutationDomain = TShaderPermutationDomain<FUseMSAADimension, FForceDebugDrawColorOutput, FUseMetalMSAAHDRDecodeDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Color)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Depth)
		SHADER_PARAMETER(FVector4f, OutputViewRectMinAndInvSize)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ColorTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ColorSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, DepthSampler)
		SHADER_PARAMETER(FVector2f, DepthTextureJitter)
		RENDER_TARGET_BINDING_SLOTS()
		END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& InParameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(InParameters, OutEnvironment);

		FPermutationDomain PermutationVector(InParameters.PermutationId);
		if (PermutationVector.Get<FForceDebugDrawColorOutput>() != 0)
		{
			OutEnvironment.SetDefine(TEXT("MIN_DEPTHTEX_UPSCALE_FACTOR"), MIN_DEPTHTEX_UPSCALE_FACTOR);
			OutEnvironment.SetDefine(TEXT("MAX_DEPTHTEX_UPSCALE_FACTOR"), MAX_DEPTHTEX_UPSCALE_FACTOR);
		}
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		const bool bUseMSAA = PermutationVector.Get<FUseMSAADimension>();
		const bool bUseMetalMSAAHDRDecodeDim = PermutationVector.Get<FUseMetalMSAAHDRDecodeDim>();

		if (bUseMSAA)
		{
			// Only SM5+ and Metal ES3.1 platforms support MSAA.
			if (IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5))
			{
				return true;
			}
			else if (IsMetalMobilePlatform(Parameters.Platform) && bUseMetalMSAAHDRDecodeDim)
			{
				//Only compile with decode dim if using metal platform on 3.1 + color output
				return PermutationVector.Get<FForceDebugDrawColorOutput>();
			}
		}
		else
		{
			//Never compile Metal decode dim permutations for non-MSAA passes
			return !bUseMetalMSAAHDRDecodeDim;
		}

		return false;
	}
};

IMPLEMENT_GLOBAL_SHADER(FTemporalUpsampleDepthPS, "/Engine/Private/PostProcessCompositePrimitives.usf", "MainTemporalUpsampleDepthPS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FPopulateCompositeDepthPS, "/Engine/Private/PostProcessCompositePrimitives.usf", "MainPopulateSceneDepthPS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FComposePrimitivesToOverlayPS, "/Engine/Private/PostProcessCompositePrimitives.usf", "MainComposePrimitivesToOverlayPS", SF_Pixel);

FRHIBlendState* GetAuthoringOverlayBlendState()
{
	return TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
}

void AddComposePrimitivesToOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FComposePrimitivesToOverlayInputs& Inputs,
	FAuthoringOverlay& Overlay)
{
	check(Overlay.IsValid());
	check(Inputs.PrimitivesColor && Inputs.PrimitivesDepth);
	check(Inputs.SceneDepth.IsValid());

	const uint32 NumMSAASamples = Inputs.PrimitivesColor->Desc.NumSamples;
	const bool bMSAADontResolve = Overlay.Color.Texture->Desc.NumSamples > 1;
	check(!bMSAADontResolve || Overlay.Color.Texture->Desc.NumSamples == NumMSAASamples);
	const bool bWriteDepth = Inputs.bWriteOverlayDepth && Overlay.Depth != nullptr;
	const FScreenPassTextureViewport PrimitivesViewport(Inputs.PrimitivesColor, Inputs.PrimitivesViewRect);
	const FScreenPassTextureViewport OverlayViewport(Overlay.Color);
	FRHISamplerState* PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	FComposePrimitivesToOverlayPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FComposePrimitivesToOverlayPS::FParameters>();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(Overlay.Color.Texture, ERenderTargetLoadAction::ELoad);
	if (bWriteDepth)
	{
		// The resolve covers the whole view rect, so no load is needed.
		PassParameters->RenderTargets[1] = FRenderTargetBinding(Overlay.Depth, ERenderTargetLoadAction::ENoAction);
	}

	PassParameters->View = View.ViewUniformBuffer;
	PassParameters->Depth = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.SceneDepth));
	PassParameters->EditorPrimitives = GetScreenPassTextureViewportParameters(PrimitivesViewport);

	PassParameters->UndistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters->UndistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	if (Inputs.LensDistortionLUT.IsEnabled())
	{
		PassParameters->UndistortingDisplacementTexture = Inputs.LensDistortionLUT.UndistortingDisplacementTexture;
	}

	PassParameters->DepthTexture = Inputs.bTestAgainstSceneDepth ? Inputs.SceneDepth.Texture : GSystemTextures.GetDepthDummy(GraphBuilder);
	PassParameters->DepthSampler = PointClampSampler;
	PassParameters->EditorPrimitivesDepth = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateWithPixelFormat(Inputs.PrimitivesDepth, PF_DepthStencil));
	PassParameters->EditorPrimitivesStencil = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateWithPixelFormat(Inputs.PrimitivesDepth, PF_X24_G8));
	PassParameters->EditorPrimitivesColor = Inputs.PrimitivesColor;

	PassParameters->PassSvPositionToViewportUV = FScreenTransform::SvPositionToViewportUV(OverlayViewport.Rect);
	PassParameters->ViewportUVToDepthUV = FScreenTransform::ChangeTextureBasisFromTo(
		FScreenPassTextureViewport(Inputs.SceneDepth), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->ViewportUVToEditorPrimitivesUV = FScreenTransform::ChangeTextureBasisFromTo(
		PrimitivesViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);

	PassParameters->bOpaqueEditorGizmo = Inputs.bOpaqueEditorGizmo;
	PassParameters->bCompositeAnyNonNullDepth = Inputs.bCompositeAnyNonNullDepth;
	PassParameters->DepthTextureJitter = Inputs.SceneDepthJitter;
	PassParameters->OccludedDitheringPatternSize = Inputs.OccludedDitheringPatternSize;
	PassParameters->OccludedDithering = Inputs.OccludedDithering;
	PassParameters->OccludedBrightness = Inputs.OccludedBrightness;

	for (int32 SampleIndex = 0; SampleIndex < int32(NumMSAASamples); SampleIndex++)
	{
		PassParameters->SampleOffsetArray[SampleIndex].X = GetMSAASampleOffsets(NumMSAASamples, SampleIndex).X;
		PassParameters->SampleOffsetArray[SampleIndex].Y = GetMSAASampleOffsets(NumMSAASamples, SampleIndex).Y;
	}

	FComposePrimitivesToOverlayPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FComposePrimitivesToOverlayPS::FSampleCountDimension>(NumMSAASamples);
	PermutationVector.Set<FComposePrimitivesToOverlayPS::FWriteDepth>(bWriteDepth);
	PermutationVector.Set<FComposePrimitivesToOverlayPS::FMSAADontResolve>(bMSAADontResolve);
	TShaderMapRef<FComposePrimitivesToOverlayPS> PixelShader(View.ShaderMap, PermutationVector);

	// Depth is a plain overwrite (no blending), the color is composited "over" previous overlay content.
	FRHIBlendState* BlendState = bWriteDepth
		? TStaticBlendState<
			CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha,
			CW_RED, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero>::GetRHI()
		: GetAuthoringOverlayBlendState();

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("ComposePrimitivesToOverlay %dx%d MSAA=%d", OverlayViewport.Rect.Width(), OverlayViewport.Rect.Height(), NumMSAASamples),
		PixelShader,
		PassParameters,
		OverlayViewport.Rect,
		BlendState);

	Overlay.bClearSceneAlpha = true;
}

void TemporalUpscaleDepthPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& InSceneColor,
	FScreenPassTexture& InOutSceneDepth,
	FVector2f& SceneDepthJitter)
{
	if (InSceneColor.ViewRect != InOutSceneDepth.ViewRect)
	{
		FIntPoint Extent = InSceneColor.Texture->Desc.Extent;
		FIntRect ViewRect = InSceneColor.ViewRect;

		// Upscale factor of the depth buffer that might be needed.
		const float UpscaleFactor = float(ViewRect.Width()) / float(InOutSceneDepth.ViewRect.Width());

		// Upscale factor shouldn't be higher than there is TAA samples, or that means there will be unrendered pixels.
		const int32 ComputeMaxUpsampleFactorDueToTAA = FMath::FloorToInt(FMath::Sqrt(float(View.TemporalJitterSequenceLength) / (UpscaleFactor * UpscaleFactor)));

		const int32 MaxRHIUpsampleFactor = FMath::Clamp(FMath::FloorToInt(float(GetMax2DTextureDimension()) / float(Extent.GetMax())), MIN_DEPTHTEX_UPSCALE_FACTOR, MAX_DEPTHTEX_UPSCALE_FACTOR);

		const int32 ComputeMaxUpsampleFactor = FMath::Clamp(ComputeMaxUpsampleFactorDueToTAA, 0, MaxRHIUpsampleFactor);

		const int32 DepthUpsampleFactor = FMath::Clamp(GetCompositeTemporalUpsampleDepthFactor(ViewRect.Size()), 0, ComputeMaxUpsampleFactor);

		// Upsample the depth at higher resolution to reduce depth intersection instability of editor primitives.
		if (DepthUpsampleFactor > 0 && View.ViewState && IsTemporalAccumulationBasedMethod(View.AntiAliasingMethod))
		{
			FScreenPassTexture History;
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
				Extent * DepthUpsampleFactor,
				FTemporalUpsampleDepthPS::OutputFormat /* PF_R32_FLOAT */,
				FClearValueBinding::None,
				TexCreate_ShaderResource | TexCreate_RenderTargetable);

			History.Texture = GraphBuilder.CreateTexture(Desc, TEXT("Composite.PrimitivesDepthHistory"));
			History.ViewRect = ViewRect * DepthUpsampleFactor;


			FTemporalUpsampleDepthPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTemporalUpsampleDepthPS::FParameters>();
			const FCompositePrimitiveView& CompositeView = CreateCompositePrimitiveView(GraphBuilder, View, ViewRect, 1);
			PassParameters->View = CompositeView.View.ViewUniformBuffer;
			PassParameters->Depth = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(InOutSceneDepth));
			PassParameters->History = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(History));
			PassParameters->DepthTextureJitter = SceneDepthJitter;

			PassParameters->DepthTexture = InOutSceneDepth.Texture;
			PassParameters->DepthSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

			// TODO
			PassParameters->VelocityTexture = GraphBuilder.RegisterExternalTexture(GSystemTextures.BlackDummy);
			PassParameters->VelocitySampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

			if (View.PrevViewInfo.CompositePrimitiveDepthHistory.IsValid())
			{
				PassParameters->PrevHistory = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(
					View.PrevViewInfo.CompositePrimitiveDepthHistory.RT[0]->GetDesc().Extent, View.PrevViewInfo.CompositePrimitiveDepthHistory.ViewportRect));
				PassParameters->PrevHistoryTexture = GraphBuilder.RegisterExternalTexture(View.PrevViewInfo.CompositePrimitiveDepthHistory.RT[0]);
				PassParameters->PrevHistorySampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
				PassParameters->bCameraCut = false;
			}
			else
			{
				PassParameters->PrevHistory = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(
					FIntPoint(1, 1), FIntRect(FIntPoint(0, 0), FIntPoint(1, 1))));
				PassParameters->PrevHistoryTexture = GraphBuilder.RegisterExternalTexture(GSystemTextures.BlackDummy);
				PassParameters->PrevHistorySampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
				PassParameters->bCameraCut = true;
			}

			PassParameters->RenderTargets[0] = FRenderTargetBinding(History.Texture, ERenderTargetLoadAction::ENoAction);

			TShaderMapRef<FTemporalUpsampleDepthPS> PixelShader(View.ShaderMap);
			FPixelShaderUtils::AddFullscreenPass(
				GraphBuilder,
				View.ShaderMap,
				RDG_EVENT_NAME("TemporalUpsampleDepth %dx%d -> %dx%d",
					InOutSceneDepth.ViewRect.Width(),
					InOutSceneDepth.ViewRect.Height(),
					History.ViewRect.Width(),
					History.ViewRect.Height()),
				PixelShader,
				PassParameters,
				History.ViewRect);

			if (!View.bStatePrevViewInfoIsReadOnly)
			{
				FTemporalAAHistory* OutputHistory = &View.ViewState->PrevFrameViewInfo.CompositePrimitiveDepthHistory;
				OutputHistory->SafeRelease();

				GraphBuilder.QueueTextureExtraction(History.Texture, &OutputHistory->RT[0]);
				OutputHistory->ViewportRect = History.ViewRect;
				OutputHistory->ReferenceBufferSize = History.Texture->Desc.Extent;
			}

			InOutSceneDepth = History;
			SceneDepthJitter = FVector2f::ZeroVector;
		}
	}
}

// Populate the MSAA depth buffer from depth buffer or temporally upscaled depth buffer
void PopulateDepthPass(FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FScreenPassTexture& InSceneColor,
	const FScreenPassTexture& InSceneDepth,
	FRDGTextureRef OutPopColor,
	FRDGTextureRef OutPopDepth,
	const FIntRect& OutputViewRect,
	const FVector2f& SceneDepthJitter,
	uint32 NumMSAASamples,
	bool bForceDrawColor,
	bool bUseMetalPlatformHDRDecode)
{
	FRHISamplerState* PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	FPopulateCompositeDepthPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FPopulateCompositeDepthPS::FParameters>();
	PassParameters->View = View.ViewUniformBuffer;

	if (bForceDrawColor)
	{
		PassParameters->ColorTexture = InSceneColor.Texture;
		PassParameters->ColorSampler = PointClampSampler;
	}

	PassParameters->Color = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(InSceneColor));
	PassParameters->Depth = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(InSceneDepth));

	FIntPoint ViewRectSize = OutputViewRect.Size();
	PassParameters->OutputViewRectMinAndInvSize = FVector4f(OutputViewRect.Min.X, OutputViewRect.Min.Y, 1.0f / ViewRectSize.X, 1.0f / ViewRectSize.Y);

	PassParameters->DepthTexture = InSceneDepth.Texture;
	PassParameters->DepthSampler = PointClampSampler;
	PassParameters->DepthTextureJitter = SceneDepthJitter;
	if (OutPopColor)
	{
		const ERenderTargetLoadAction ColorLoadAction = View.IsPrimarySceneView() ? ERenderTargetLoadAction::ENoAction : ERenderTargetLoadAction::ELoad;
		PassParameters->RenderTargets[0] = FRenderTargetBinding(OutPopColor, ColorLoadAction);
	}
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(OutPopDepth, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::EClear, FExclusiveDepthStencil::DepthWrite_StencilWrite);

	FPopulateCompositeDepthPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FPopulateCompositeDepthPS::FUseMSAADimension>(NumMSAASamples > 1);
	PermutationVector.Set< FPopulateCompositeDepthPS::FForceDebugDrawColorOutput>(bForceDrawColor);
	PermutationVector.Set< FPopulateCompositeDepthPS::FUseMetalMSAAHDRDecodeDim>(NumMSAASamples > 1 && bForceDrawColor && bUseMetalPlatformHDRDecode);
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
	TShaderMapRef<FPopulateCompositeDepthPS> PixelShader(ShaderMap, PermutationVector);

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		ShaderMap,
		RDG_EVENT_NAME("PopulateDepth %dx%d%s",
			OutputViewRect.Width(),
			OutputViewRect.Height(),
			NumMSAASamples > 1 ? TEXT(" MSAA") : TEXT("")),
		PixelShader,
		PassParameters,
		OutputViewRect,
		/* BlendState = */ nullptr,
		/* RasterizerState = */ nullptr,
		TStaticDepthStencilState<true, CF_Always>::GetRHI());
}

#endif //UE_ENABLE_DEBUG_DRAWING
