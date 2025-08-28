// Copyright Epic Games, Inc. All Rights Reserved.

#include "PostProcess/PostProcessCompositeDebugPrimitives.h"
#if UE_ENABLE_DEBUG_DRAWING
#include "ScenePrivate.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessing.h"

#include "InstanceCulling/InstanceCullingOcclusionQuery.h"

BEGIN_SHADER_PARAMETER_STRUCT(FDebugPrimitivesPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

struct FDebugPrimitivesDrawingContext
{
	const FViewInfo* DebugView = nullptr;
	FRDGTextureRef DebugPrimitiveColor = nullptr;
	FRDGTextureRef DebugPrimitiveDepth = nullptr;
};

static FDebugPrimitivesDrawingContext InitializeDebugPrimitiveTextures(
	FRDGBuilder& GraphBuilder, 
	const FViewInfo& View,
	const FCompositePrimitiveInputs& Inputs,
	const FScreenPassRenderTarget& Output)
{
	// Setup view
	const FIntRect ViewRect = Output.ViewRect;
	FIntPoint Extent = Output.Texture->Desc.Extent;

	FViewFamilyInfo* ViewFamily = (FViewFamilyInfo*)View.Family;
	int NumMSAASamples = 1;
#if WITH_EDITOR
	NumMSAASamples = ViewFamily->SceneTexturesConfig.EditorPrimitiveNumSamples;
#endif

	const FViewInfo* DebugView = CreateCompositePrimitiveView(View, ViewRect, NumMSAASamples);	

	// Setup textures
	const FRDGTextureDesc ColorDesc(FRDGTextureDesc::Create2D(Extent, PF_B8G8R8A8, FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable, 1, NumMSAASamples));
	FRDGTextureRef DebugPrimitiveColor = GraphBuilder.CreateTexture(ColorDesc, TEXT("Debug.PrimitivesColor"));

	const FRDGTextureDesc DepthDesc(FRDGTextureDesc::Create2D(Extent, PF_DepthStencil, FClearValueBinding::DepthFar, TexCreate_ShaderResource | TexCreate_DepthStencilTargetable, 1, NumMSAASamples));
	FRDGTextureRef DebugPrimitiveDepth = GraphBuilder.CreateTexture(DepthDesc, TEXT("Debug.PrimitivesDepth"));

	// Depth testing with scenedepth currently occurs after msaa resolve, so no depth copy/upscale here.
	// This means we can perform depth sorting/testing amongst the debug primitives that are drawn, while
	// 'disabling' depth testing of the result when compositing with the rest of the view, i.e. draw occluded lines.
	const bool bCopyDepth = false;
	if (bCopyDepth)
	{
		FScreenPassTexture UpsampledDepth = Inputs.SceneDepth;
		FVector2f SceneDepthJitter = FVector2f(View.TemporalJitterPixels);

		if (IsTemporalAccumulationBasedMethod(View.AntiAliasingMethod))
		{
			TemporalUpscaleDepthPass(GraphBuilder,
									 *DebugView,
									 Inputs.SceneColor,
									 UpsampledDepth,
									 SceneDepthJitter);
		}

		//Simple element pixel shaders do not output background color for composite, 
		//so this allows the background to be drawn to the RT at the same time as depth without adding extra draw calls
		PopulateDepthPass(GraphBuilder,
						  *DebugView,
						  Inputs.SceneColor,
						  UpsampledDepth,
						  DebugPrimitiveColor,
						  DebugPrimitiveDepth,
						  SceneDepthJitter,
						  NumMSAASamples,
						  true,
						  Inputs.bUseMetalMSAAHDRDecode);
	}
	else
	{
		AddClearRenderTargetPass(GraphBuilder, DebugPrimitiveColor);
		AddClearDepthStencilPass(GraphBuilder, DebugPrimitiveDepth);
	}

	FDebugPrimitivesDrawingContext Result {};
	Result.DebugView = DebugView;
	Result.DebugPrimitiveColor = DebugPrimitiveColor;
	Result.DebugPrimitiveDepth = DebugPrimitiveDepth;

	return Result;
}

static bool DrawDebugPDE(
	FRDGBuilder& GraphBuilder,
	FDebugPrimitivesDrawingContext& Context,
	const FScreenPassTextureViewport& OutputViewport)
{
	if (!Context.DebugView->DebugSimpleElementCollector.HasAnyPrimitives())
	{
		return false;
	}

	//Composite the debug draw elements into the scene
	FDebugPrimitivesPassParameters* PassParameters = GraphBuilder.AllocParameters<FDebugPrimitivesPassParameters>();
	PassParameters->View = Context.DebugView->GetShaderParameters();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(Context.DebugPrimitiveColor, ERenderTargetLoadAction::EClear);
	PassParameters->RenderTargets[0].SetLoadAction(ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(Context.DebugPrimitiveDepth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DrawDebugPrimitives"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, DebugView=Context.DebugView, OutputViewport](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		RHICmdList.SetViewport(OutputViewport.Rect.Min.X, OutputViewport.Rect.Min.Y, 0.0f, OutputViewport.Rect.Max.X, OutputViewport.Rect.Max.Y, 1.0f);

		FMeshPassProcessorRenderState DrawRenderState;
		DrawRenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthWrite_StencilWrite);
		DrawRenderState.SetBlendState(TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_One>::GetRHI());

		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());		
		DebugView->DebugSimpleElementCollector.DrawBatchedElements(RHICmdList, DrawRenderState, *DebugView, EBlendModeFilter::OpaqueAndMasked, SDPG_World);

		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_Always>::GetRHI());
		DebugView->DebugSimpleElementCollector.DrawBatchedElements(RHICmdList, DrawRenderState, *DebugView, EBlendModeFilter::OpaqueAndMasked, SDPG_Foreground);		
	});

	return true;
}

static void ComposeDebugPrimitives(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FCompositePrimitiveInputs& Inputs,
	FDebugPrimitivesDrawingContext& Context,
	const FScreenPassRenderTarget& Output)
{
	FScreenPassRenderTarget DepthOutput = Inputs.OverrideDepthOutput;
	int NumMSAASamples = Context.DebugPrimitiveColor->Desc.NumSamples;
	
	FScreenPassTexture SceneDepth = Inputs.SceneDepth;
	FVector2f SceneDepthJitter = FVector2f(View.TemporalJitterPixels);

	bool bCompositeAnyNonNullDepth = true;

	FRHISamplerState* PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	const bool bOpaqueEditorGizmo = View.Family->EngineShowFlags.OpaqueCompositeEditorPrimitives || View.Family->EngineShowFlags.Wireframe;

	FCompositePostProcessPrimitivesPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositePostProcessPrimitivesPS::FParameters>();
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

	bool bOutputIsMSAA = Output.Texture->Desc.NumSamples > 1;
	if (DepthOutput.IsValid())
	{
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(DepthOutput.Texture, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite);
		verify(Output.Texture->Desc.NumSamples == DepthOutput.Texture->Desc.NumSamples);
	}

	PassParameters->View = View.ViewUniformBuffer;
	PassParameters->Color = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.SceneColor));
	PassParameters->Depth = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(SceneDepth));

	PassParameters->UndistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters->UndistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	if (Inputs.LensDistortionLUT.IsEnabled())
	{
		PassParameters->UndistortingDisplacementTexture = Inputs.LensDistortionLUT.UndistortingDisplacementTexture;
	}

	PassParameters->ColorTexture = Inputs.SceneColor.Texture;
	PassParameters->ColorSampler = PointClampSampler;
	PassParameters->DepthTexture = SceneDepth.Texture;
	PassParameters->DepthSampler = PointClampSampler;
	PassParameters->EditorPrimitivesDepth = Context.DebugPrimitiveDepth;
	PassParameters->EditorPrimitivesColor = Context.DebugPrimitiveColor;
		
	PassParameters->PassSvPositionToViewportUV = FScreenTransform::SvPositionToViewportUV(Output.ViewRect);
	PassParameters->ViewportUVToColorUV = FScreenTransform::ChangeTextureBasisFromTo(
		FScreenPassTextureViewport(Inputs.SceneColor), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->ViewportUVToDepthUV = FScreenTransform::ChangeTextureBasisFromTo(
		FScreenPassTextureViewport(SceneDepth), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		
	PassParameters->bOpaqueEditorGizmo = bOpaqueEditorGizmo;
	PassParameters->bCompositeAnyNonNullDepth = bCompositeAnyNonNullDepth;
	PassParameters->DepthTextureJitter = SceneDepthJitter;
	PassParameters->bProcessAlpha = IsPostProcessingWithAlphaChannelSupported();

	for (int32 i = 0; i < int32(NumMSAASamples); i++)
	{
		PassParameters->SampleOffsetArray[i].X = GetMSAASampleOffsets(NumMSAASamples, i).X;
		PassParameters->SampleOffsetArray[i].Y = GetMSAASampleOffsets(NumMSAASamples, i).Y;
	}

	FCompositePostProcessPrimitivesPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FCompositePostProcessPrimitivesPS::FSampleCountDimension>(NumMSAASamples);
	PermutationVector.Set<FCompositePostProcessPrimitivesPS::FMSAADontResolve>(bOutputIsMSAA);
	PermutationVector.Set<FCompositePostProcessPrimitivesPS::FWriteDepth>(DepthOutput.IsValid());

	TShaderMapRef<FCompositePostProcessPrimitivesPS> PixelShader(View.ShaderMap, PermutationVector);
		
	FRHIDepthStencilState* DepthStencilState = nullptr;
	if (DepthOutput.IsValid())
	{
		DepthStencilState = TStaticDepthStencilState<true, CF_Always>::GetRHI();
	}

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("Composite %dx%d MSAA=%d", Output.ViewRect.Width(), Output.ViewRect.Height(), NumMSAASamples),
		PixelShader,
		PassParameters,
		Output.ViewRect,
		nullptr,
		nullptr,
		DepthStencilState);
}

bool IsDebugPrimitivePassEnabled(const FViewInfo& View)
{
	static bool bIsForceDisabled = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.ForceDebugViewModes"))->GetValueOnAnyThread() == 2;
	if (bIsForceDisabled || !View.Family->EngineShowFlags.CompositeDebugPrimitives)
	{
		return false;
	}

	bool bHasDebugPDEPrimitives = View.DebugSimpleElementCollector.HasAnyPrimitives();
	bool bVisualizeInstanceOcclusionCulling = View.Family->EngineShowFlags.VisualizeInstanceOcclusionQueries;

	return bHasDebugPDEPrimitives || bVisualizeInstanceOcclusionCulling;
}

FScreenPassTexture AddDebugPrimitivePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FCompositePrimitiveInputs& Inputs)
{
	check(Inputs.SceneColor.IsValid());
	check(Inputs.SceneDepth.IsValid());

	RDG_EVENT_SCOPE(GraphBuilder, "CompositeDebugPrimitives");

	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Inputs.SceneColor, View.GetOverwriteLoadAction(), TEXT("Debug.DrawPrimitivesColor"));
	}
	const FScreenPassTextureViewport OutputViewport(Output);

	FDebugPrimitivesDrawingContext Context = InitializeDebugPrimitiveTextures(GraphBuilder, View, Inputs, Output);

	bool bHasDrawn = DrawDebugPDE(GraphBuilder, Context, OutputViewport);

	{
		FScene* Scene = (FScene*)View.Family->Scene;
		if (View.Family->EngineShowFlags.VisualizeInstanceOcclusionQueries && Scene && Scene->InstanceCullingOcclusionQueryRenderer)
		{
			Scene->InstanceCullingOcclusionQueryRenderer->RenderDebug(GraphBuilder, Scene->GPUScene, *Context.DebugView, OutputViewport.Rect, Context.DebugPrimitiveColor, Context.DebugPrimitiveDepth);
			bHasDrawn = true;
		}
	}

	if (bHasDrawn)
	{
		ComposeDebugPrimitives(GraphBuilder, View, Inputs, Context, Output);
	}
	else
	{
		AddDrawTexturePass(GraphBuilder, View, Inputs.SceneColor, Output);
	}

	return MoveTemp(Output);
}

#endif