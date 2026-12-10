// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessCompositeDebugPrimitives.h"
#include "ShowFlags/DebugShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ShowFlags/EditorShowFlags.h"
#if UE_ENABLE_DEBUG_DRAWING
#include "ElementDrawer.h"
#include "ScenePrivate.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessing.h"

#include "InstanceCulling/InstanceCullingOcclusionQuery.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"
#include "Visualization/PrimitiveOcclusionVisualization.h"
#include "Visualization/ShadowFrustumsVisualization.h"
#include "VisualizeLightShape.h"

BEGIN_SHADER_PARAMETER_STRUCT(FDebugPrimitivesPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

struct FDebugPrimitivesDrawingContext
{
	// Composite primitive view at the output's view rect (see CreateCompositePrimitiveView).
	const FCompositePrimitiveView* DebugView = nullptr;

	// The parent view's debug primitives, drawn with DebugView.
	const FSimpleElementCollector* DebugElements = nullptr;

	FRDGTextureRef DebugPrimitiveColor = nullptr;
	FRDGTextureRef DebugPrimitiveDepth = nullptr;

	// Scene depth at post-TSR SceneColor resolution, depth tested and written by SDPG_World primitives.
	FRDGTextureRef UpscaledSceneDepth = nullptr;

	// SDPG_World primitives are drawn here instead of into the overlay when lens distortion is applied, so they can be distorted when resolved.
	FRDGTextureRef WorldPrimitiveColor = nullptr;

	FLensDistortionLUT LensDistortionLUT;

	FScreenPassTexture SceneColor {};
	FScreenPassTexture SceneDepth {};

	TArray<const FElementDrawer*, TInlineAllocator<1>> ElementDrawers;

	/** Whether the view's debug primitives or the element drawers have batched elements in the depth priority group. */
	bool HasPrimitives(ESceneDepthPriorityGroup DepthPriorityGroup) const
	{
		if (DebugElements->HasPrimitives(DepthPriorityGroup))
		{
			return true;
		}

		for (const FElementDrawer* ElementDrawer : ElementDrawers)
		{
			if (ElementDrawer->HasPrimitives(DepthPriorityGroup))
			{
				return true;
			}
		}
		return false;
	}

	/** Draws the batched elements of the view's debug primitives and the element drawers in the depth priority group. */
	void DrawBatchedElements(FRHICommandList& RHICmdList, const FMeshPassProcessorRenderState& DrawRenderState, ESceneDepthPriorityGroup DepthPriorityGroup) const
	{
		const uint32 NumInstances = 1;
		const bool bWriteAlphaCoverage = true;
		DebugElements->DrawBatchedElements(RHICmdList, DrawRenderState, DebugView->View, EBlendModeFilter::OpaqueAndMasked, DepthPriorityGroup, NumInstances, bWriteAlphaCoverage);
		for (const FElementDrawer* ElementDrawer : ElementDrawers)
		{
			ElementDrawer->DrawBatchedElements(RHICmdList, DrawRenderState, DebugView->View, EBlendModeFilter::OpaqueAndMasked, DepthPriorityGroup, NumInstances, bWriteAlphaCoverage);
		}
	}
};

static FDebugPrimitivesDrawingContext InitializeDebugPrimitiveTextures(
	FRDGBuilder& GraphBuilder, 
	const FViewInfo& View,
	const FDebugPrimitiveInputs& Inputs,
	const FScreenPassTexture& Output)
{
	// Setup view
	const FIntRect ViewRect = Output.ViewRect;
	FIntPoint OutputExtent = Output.Texture->Desc.Extent;
	FIntPoint SceneColorExtent = Inputs.SceneColor.Texture->Desc.Extent;

	FViewFamilyInfo* ViewFamily = (FViewFamilyInfo*)View.Family;
	int NumMSAASamples = 1;
#if WITH_EDITOR
	NumMSAASamples = ViewFamily->SceneTexturesConfig.EditorPrimitiveNumSamples;
#endif

	const FCompositePrimitiveView* DebugView = &CreateCompositePrimitiveView(GraphBuilder, View, ViewRect, NumMSAASamples);

	// Setup textures
	const FRDGTextureDesc ColorDesc(FRDGTextureDesc::Create2D(OutputExtent, PF_B8G8R8A8, FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable, 1, NumMSAASamples));
	FRDGTextureRef DebugPrimitiveColor = GraphBuilder.CreateTexture(ColorDesc, TEXT("Debug.PrimitivesColor"));

	FRDGTextureDesc DepthDesc(FRDGTextureDesc::Create2D(OutputExtent, PF_DepthStencil, FClearValueBinding::DepthFar, TexCreate_ShaderResource | TexCreate_DepthStencilTargetable, 1, NumMSAASamples));
	DepthDesc.AliasableFormats.Add(PF_X24_G8);
	FRDGTextureRef DebugPrimitiveDepth = GraphBuilder.CreateTexture(DepthDesc, TEXT("Debug.PrimitivesDepth"));
	
	
	AddClearRenderTargetPass(GraphBuilder, DebugPrimitiveColor);
	AddClearDepthStencilPass(GraphBuilder, DebugPrimitiveDepth);

	// Matches the single sampled authoring overlay, which SDPG_World primitives are drawn into.
	FRDGTextureDesc UpscaledSceneDepthDesc(FRDGTextureDesc::Create2D(SceneColorExtent, PF_DepthStencil, FClearValueBinding::DepthFar, TexCreate_ShaderResource | TexCreate_DepthStencilTargetable));
	
	UpscaledSceneDepthDesc.AliasableFormats.Add(PF_X24_G8);
	FRDGTextureRef UpscaledSceneDepth = GraphBuilder.CreateTexture(UpscaledSceneDepthDesc, TEXT("Debug.UpscaledWorldDepth"));

	FDebugPrimitivesDrawingContext Result {};
	Result.DebugView = DebugView;
	Result.DebugElements = &View.DebugSimpleElementCollector;
	Result.ElementDrawers = Inputs.ElementDrawers;

	FRDGTextureRef WorldPrimitiveColor = nullptr;
	if (Inputs.LensDistortionLUT.IsEnabled() && Result.HasPrimitives(SDPG_World))
	{
		const FRDGTextureDesc WorldColorDesc(FRDGTextureDesc::Create2D(SceneColorExtent, PF_B8G8R8A8, FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable));
		WorldPrimitiveColor = GraphBuilder.CreateTexture(WorldColorDesc, TEXT("Debug.WorldPrimitivesColor"));
	}

	// Debug primitives with SDPG_World are depth tested against the scene depth, and drawn into the authoring overlay (or WorldPrimitiveColor with lens distortion).
	// SceneDepth is upscaled, to match the size of post-TSR SceneColor.
	// Other debug primitives are only depth tested amongst themselves, and drawn to PrimitivesColor/PrimitivesDepth.
	// Finally, PrimitivesColor is resolved into the authoring overlay, unaffected by SceneDepth occlusion (neither dithered nor darkened).
	{
		PopulateDepthPass(GraphBuilder,
						  DebugView->View,
						  Inputs.SceneColor,
						  Inputs.StableSceneDepth,
						  nullptr,
						  UpscaledSceneDepth,
						  Inputs.SceneColor.ViewRect,
						  Inputs.StableSceneDepthJitter,
						  UpscaledSceneDepth->Desc.NumSamples,
						  false,
						  Inputs.bUseMetalMSAAHDRDecode);
	}

	Result.DebugPrimitiveColor = DebugPrimitiveColor;
	Result.DebugPrimitiveDepth = DebugPrimitiveDepth;
	Result.UpscaledSceneDepth = UpscaledSceneDepth;
	Result.WorldPrimitiveColor = WorldPrimitiveColor;
	Result.LensDistortionLUT = Inputs.LensDistortionLUT;
	Result.SceneColor = Inputs.SceneColor;
	Result.SceneDepth = Inputs.SceneDepth;

	return Result;
}

static bool DrawDebugPDE(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FDebugPrimitivesDrawingContext& Context,
	const FScreenPassTextureViewport& OutputViewport,
	FAuthoringOverlay& Overlay)
{
	const bool bHasWorldPrimitives = Context.HasPrimitives(SDPG_World);
	const bool bHasForegroundPrimitives = Context.HasPrimitives(SDPG_Foreground);
	if (!bHasWorldPrimitives && !bHasForegroundPrimitives)
	{
		return false;
	}

	// Draw SDPG_World elements into the overlay, depth tested with SceneDepth.
	if (bHasWorldPrimitives)
	{
		FDebugPrimitivesPassParameters* PassParameters = GraphBuilder.AllocParameters<FDebugPrimitivesPassParameters>();
		PassParameters->View = Context.DebugView->View.GetShaderParameters();
		PassParameters->RenderTargets[0] = Context.WorldPrimitiveColor
			? FRenderTargetBinding(Context.WorldPrimitiveColor, ERenderTargetLoadAction::EClear)
			: FRenderTargetBinding(Overlay.Color.Texture, ERenderTargetLoadAction::ELoad);
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(Context.UpscaledSceneDepth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("DrawDebugPrimitives(SDPG_World)"),
			PassParameters,
			ERDGPassFlags::Raster,
			[PassParameters, Context, ViewportRect=Context.SceneColor.ViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(ViewportRect.Min.X, ViewportRect.Min.Y, 0.0f, ViewportRect.Max.X, ViewportRect.Max.Y, 1.0f);

			// The blend state is overridden per element by FBatchedElements, based on the element's blend mode.
			FMeshPassProcessorRenderState DrawRenderState;
			DrawRenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthWrite_StencilWrite);
			DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());

			DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());

			Context.DrawBatchedElements(RHICmdList, DrawRenderState, SDPG_World);
		});

		// Resolving the premultiplied color "over" the overlay matches drawing directly into it, but also applies lens distortion.
		if (Context.WorldPrimitiveColor)
		{
			FComposePrimitivesToOverlayInputs ResolveInputs;
			ResolveInputs.PrimitivesColor = Context.WorldPrimitiveColor;
			ResolveInputs.PrimitivesDepth = Context.UpscaledSceneDepth;
			ResolveInputs.PrimitivesViewRect = Context.SceneColor.ViewRect;
			ResolveInputs.SceneDepth = Context.SceneDepth;
			ResolveInputs.bTestAgainstSceneDepth = false;
			ResolveInputs.LensDistortionLUT = Context.LensDistortionLUT;
			ResolveInputs.bWriteOverlayDepth = false;

			AddComposePrimitivesToOverlayPass(GraphBuilder, View, ResolveInputs, Overlay);
		}
	}

	// Draw SDPG_Foreground elements, depth tested only with other debug primitives
	if (bHasForegroundPrimitives)
	{
		FDebugPrimitivesPassParameters* PassParameters = GraphBuilder.AllocParameters<FDebugPrimitivesPassParameters>();
		PassParameters->View = Context.DebugView->View.GetShaderParameters();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(Context.DebugPrimitiveColor, ERenderTargetLoadAction::EClear);
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(Context.DebugPrimitiveDepth, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::EClear, FExclusiveDepthStencil::DepthWrite_StencilWrite);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("DrawDebugPrimitives(SDPG_Foreground)"),
			PassParameters,
			ERDGPassFlags::Raster,
			[PassParameters, Context, OutputViewport](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(OutputViewport.Rect.Min.X, OutputViewport.Rect.Min.Y, 0.0f, OutputViewport.Rect.Max.X, OutputViewport.Rect.Max.Y, 1.0f);

			// The blend state is overridden per element by FBatchedElements, based on the element's blend mode.
			FMeshPassProcessorRenderState DrawRenderState;
			DrawRenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthWrite_StencilWrite);
			DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());

			DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_Always>::GetRHI());

			Context.DrawBatchedElements(RHICmdList, DrawRenderState, SDPG_Foreground);
		});
	}

	return true;
}

static void ComposeDebugPrimitives(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FDebugPrimitiveInputs& Inputs,
	FDebugPrimitivesDrawingContext& Context,
	FAuthoringOverlay& Overlay)
{
	FComposePrimitivesToOverlayInputs ResolveInputs;
	ResolveInputs.PrimitivesColor = Context.DebugPrimitiveColor;
	ResolveInputs.PrimitivesDepth = Context.DebugPrimitiveDepth;
	ResolveInputs.PrimitivesViewRect = Context.DebugView->ViewRect;
	ResolveInputs.SceneDepth = Context.SceneDepth;
	ResolveInputs.SceneDepthJitter = FVector2f(View.TemporalJitterPixels);
	ResolveInputs.bTestAgainstSceneDepth = true;
	ResolveInputs.LensDistortionLUT = Inputs.LensDistortionLUT;
	ResolveInputs.bOpaqueEditorGizmo = View.Family->EngineShowFlags.As<FEditorShowFlags>().OpaqueCompositeEditorPrimitives || View.Family->EngineShowFlags.As<FPrimitiveShowFlags>().Wireframe;
	ResolveInputs.bCompositeAnyNonNullDepth = false;
	// Occluded debug primitives are neither dithered nor darkened.
	ResolveInputs.OccludedDithering = 0.0f;
	ResolveInputs.OccludedBrightness = 1.0f;
	ResolveInputs.bWriteOverlayDepth = false;

	AddComposePrimitivesToOverlayPass(GraphBuilder, View, ResolveInputs, Overlay);
}

void AddDebugPrimitivePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	int32 ViewIndex,
	FSceneUniformBuffer& SceneUniformBuffer,
	const FDebugPrimitiveInputs& Inputs,
	FAuthoringOverlay& Overlay)
{
	check(Inputs.SceneColor.IsValid());
	check(Inputs.SceneDepth.IsValid());
	check(Inputs.StableSceneDepth.IsValid());
	check(Overlay.IsValid());

	RDG_EVENT_SCOPE(GraphBuilder, "CompositeDebugPrimitives");

	const FScreenPassTextureViewport OutputViewport(Overlay.Color);

	FDebugPrimitivesDrawingContext Context = InitializeDebugPrimitiveTextures(GraphBuilder, View, Inputs, Overlay.Color);

	bool bHasDrawn = DrawDebugPDE(GraphBuilder, View, Context, OutputViewport, Overlay);

	{
		const EDebugViewShaderMode DebugViewMode = View.Family->GetDebugViewShaderMode();

		FScene* Scene = (FScene*)View.Family->Scene;
		if (View.Family->EngineShowFlags.As<FVisualizeInstanceOcclusionQueriesShowFlags>().Enabled && Scene && Scene->InstanceCullingOcclusionQueryRenderer)
		{
			Scene->InstanceCullingOcclusionQueryRenderer->RenderDebug(GraphBuilder, Scene->GPUScene, View, Context.DebugView->View, OutputViewport.Rect, Context.DebugPrimitiveColor, Context.DebugPrimitiveDepth);
			bHasDrawn = true;
		}

		if (Inputs.VirtualShadowMapArray && DebugViewMode == DVSM_ShadowCasters)
		{
#if VSM_ENABLE_VISUALIZATION
			Inputs.VirtualShadowMapArray->RenderShadowCasterBounds(GraphBuilder, Context.DebugView->View, ViewIndex, SceneUniformBuffer, OutputViewport.Rect, Context.DebugPrimitiveColor, Context.DebugPrimitiveDepth, Context.UpscaledSceneDepth);
			bHasDrawn = true;
#endif
		}

		if (VisualizeLightShape::ShouldRender(View))
		{
			VisualizeLightShape::RenderToAuthoringOverlay(GraphBuilder, View, Context.DebugView->View, OutputViewport.Rect, Context.DebugPrimitiveColor, Context.UpscaledSceneDepth);
			bHasDrawn = true;
		}
	}

	if (bHasDrawn)
	{
		ComposeDebugPrimitives(GraphBuilder, View, Inputs, Context, Overlay);
	}
}

#endif // UE_ENABLE_DEBUG_DRAWING

bool IsDebugPrimitivePassEnabled(const FViewInfo& View)
{
#if UE_ENABLE_DEBUG_DRAWING
	static bool bIsForceDisabled = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.ForceDebugViewModes"))->GetValueOnAnyThread() == 2;
	if (bIsForceDisabled || !View.Family->EngineShowFlags.As<FDebugShowFlags>().CompositeDebugPrimitives)
	{
		return false;
	}

	bool bHasDebugPDEPrimitives = View.DebugSimpleElementCollector.HasAnyPrimitives();
	bool bVisualizeInstanceOcclusionCulling = View.Family->EngineShowFlags.As<FVisualizeInstanceOcclusionQueriesShowFlags>().Enabled;
	bool bVisualizeShadowCasters = View.Family->EngineShowFlags.As<FVisualizeShowFlags>().VisualizeShadowCasters;
	bool bVisualizeShadowFrustums = View.Family->EngineShowFlags.As<FShadowFrustumsShowFlags>().Enabled;
	bool bVisualizePrimitiveOcclusion = UE::Renderer::PrimitiveOcclusion::IsOverlayEnabled(View.Family->EngineShowFlags);
	bool bVisualizeLightShape = VisualizeLightShape::ShouldRender(View);

	return bHasDebugPDEPrimitives || bVisualizeInstanceOcclusionCulling || bVisualizeShadowCasters || bVisualizeShadowFrustums || bVisualizePrimitiveOcclusion || bVisualizeLightShape;
#else
	return false;
#endif
}
