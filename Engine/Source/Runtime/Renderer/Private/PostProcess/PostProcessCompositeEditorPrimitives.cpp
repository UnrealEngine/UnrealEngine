// Copyright Epic Games, Inc. All Rights Reserved.

#include "PostProcess/PostProcessCompositeEditorPrimitives.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "Annotations/AnnotationSceneExtension.h"
#include "EditorPrimitivesRendering.h"
#include "MeshPassProcessor.inl"
#include "BasePassRendering.h"
#include "MobileBasePassRendering.h"
#include "AmbientLightingVolumeRendering.h"
#include "PixelShaderUtils.h"
#include "Substrate/Substrate.h"
#include "MeshEdgesRendering.h"

namespace
{
struct FEditorPrimitivesDrawingContext
{
	// Composite primitive view at the scene color's view rect (see CreateCompositePrimitiveView).
	const FCompositePrimitiveView* EditorView = nullptr;

	// EditorPrimitives* textures, at UnscaledViewRect size
	FRDGTextureRef EditorPrimitiveColor = nullptr;
	FRDGTextureRef EditorPrimitiveDepth = nullptr;

	bool bCompositeAnyNonNullDepth;
};

// Wireframe and MeshEdges also use the editor primitive textures, so the layer can be enabled without drawing editor primitives.
static bool ShouldDrawEditorPrimitives(const FEngineShowFlags& ShowFlags)
{
	return ShowFlags.AuthoringOverlay && ShowFlags.EditorPrimitives;
}

// The render functions draw View's editor elements with EditorView, its composite primitive view (the mesh draw commands bind EditorView's
// uniform buffers through the pass parameters; DrawDynamicMeshPass reads only state the two views share, and View's dynamic primitives).
static void RenderEditorPrimitives(FRHICommandList& RHICmdList, const FViewInfo& View, const FSceneView& EditorView, FMeshPassProcessorRenderState& DrawRenderState, FInstanceCullingManager& InstanceCullingManager, const FAnnotationSceneExtensionRenderer* AnnotationRenderer)
{
	// Always depth test against other editor primitives
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<
		true, CF_DepthNearOrEqual,
		true, CF_Always, SO_Keep, SO_Keep, SO_Replace,
		false, CF_Always, SO_Keep, SO_Keep, SO_Keep,
		0xFF, GET_STENCIL_BIT_MASK(RECEIVE_DECAL, 1) | STENCIL_LIGHTING_CHANNELS_MASK(0x7)>::GetRHI());

	DrawDynamicMeshPass(View, RHICmdList,
		[&View, &EditorView, &DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
	{
		FEditorPrimitivesBasePassMeshProcessor PassMeshProcessor(
			View.Family->Scene->GetRenderScene(),
			View.GetFeatureLevel(),
			&EditorView,
			DrawRenderState,
			false,
			DynamicMeshPassContext);

		const uint64 DefaultBatchElementMask = ~0ull;
		const int32 NumDynamicEditorMeshBatches = View.DynamicEditorMeshElements.Num();

		for (int32 MeshIndex = 0; MeshIndex < NumDynamicEditorMeshBatches; MeshIndex++)
		{
			const FMeshBatchAndRelevance& MeshAndRelevance = View.DynamicEditorMeshElements[MeshIndex];

			if (MeshAndRelevance.GetHasOpaqueOrMaskedMaterial() || View.Family->EngineShowFlags.Wireframe)
			{
				PassMeshProcessor.AddMeshBatch(*MeshAndRelevance.Mesh, DefaultBatchElementMask, MeshAndRelevance.PrimitiveSceneProxy);
			}
		}

		for (int32 MeshIndex = 0; MeshIndex < View.ViewMeshElements.Num(); MeshIndex++)
		{
			const FMeshBatch& MeshBatch = View.ViewMeshElements[MeshIndex];
			PassMeshProcessor.AddMeshBatch(MeshBatch, DefaultBatchElementMask, nullptr);
		}
	});

	// EditorPrimitiveColor is premultiplied with coverage in alpha.
	const uint32 NumInstances = 1;
	const bool bWriteAlphaCoverage = true;
	const bool bHitTesting = false;

	View.EditorSimpleElementCollector.DrawBatchedElements(RHICmdList, DrawRenderState, EditorView, EBlendModeFilter::OpaqueAndMasked, SDPG_World, NumInstances, bWriteAlphaCoverage);
	if (AnnotationRenderer)
	{
		AnnotationRenderer->DrawInPass(EAnnotationPass::EditorPrimitives, RHICmdList, DrawRenderState, EditorView, EBlendModeFilter::OpaqueAndMasked, SDPG_World, NumInstances, bWriteAlphaCoverage);
	}

	// Draw the view's batched simple elements(lines, sprites, etc).
	View.BatchedViewElements.Draw(RHICmdList, DrawRenderState, EditorView, bHitTesting, 1.0f, EBlendModeFilter::All, NumInstances, bWriteAlphaCoverage);
}

static void RenderTranslucentEditorPrimitives(FRHICommandList& RHICmdList, const FViewInfo& View, const FSceneView& EditorView, FMeshPassProcessorRenderState& DrawRenderState)
{
	// Depth tested against the scene and opaque editor primitives, but doesn't write depth, so foreground primitives still draw on top.
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI());

	DrawDynamicMeshPass(View, RHICmdList,
		[&View, &EditorView, &DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
	{
		FEditorPrimitivesBasePassMeshProcessor PassMeshProcessor(
			View.Family->Scene->GetRenderScene(),
			View.GetFeatureLevel(),
			&EditorView,
			DrawRenderState,
			true,
			DynamicMeshPassContext);

		const uint64 DefaultBatchElementMask = ~0ull;

		for (int32 MeshIndex = 0; MeshIndex < View.ViewMeshElements.Num(); MeshIndex++)
		{
			const FMeshBatch& MeshBatch = View.ViewMeshElements[MeshIndex];
			PassMeshProcessor.AddMeshBatch(MeshBatch, DefaultBatchElementMask, nullptr);
		}
	});
}

static void RenderForegroundTranslucentEditorPrimitives(FRHICommandList& RHICmdList, const FViewInfo& View, const FSceneView& EditorView, FMeshPassProcessorRenderState& DrawRenderState, FInstanceCullingManager& InstanceCullingManager)
{
	// Force all translucent editor primitives to standard translucent rendering
	DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());

	// Drawn into the authoring overlay, whose alpha stores coverage.
	const uint32 NumInstances = 1;
	const bool bWriteAlphaCoverage = true;
	const bool bHitTesting = false;

	View.EditorSimpleElementCollector.DrawBatchedElements(RHICmdList, DrawRenderState, EditorView, EBlendModeFilter::Translucent, SDPG_Foreground, NumInstances, bWriteAlphaCoverage);

	DrawDynamicMeshPass(View, RHICmdList,
		[&View, &EditorView, &DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FEditorPrimitivesBasePassMeshProcessor PassMeshProcessor(
				View.Family->Scene->GetRenderScene(),
				View.GetFeatureLevel(),
				&EditorView,
				DrawRenderState,
				true,
				DynamicMeshPassContext);

			const uint64 DefaultBatchElementMask = ~0ull;

			for (int32 MeshIndex = 0; MeshIndex < View.TopViewMeshElements.Num(); MeshIndex++)
			{
				const FMeshBatch& MeshBatch = View.TopViewMeshElements[MeshIndex];
				PassMeshProcessor.AddMeshBatch(MeshBatch, DefaultBatchElementMask, nullptr);
			}
		});
	
	View.TopBatchedViewElements.Draw(RHICmdList, DrawRenderState, EditorView, bHitTesting, 1.0f, EBlendModeFilter::Translucent, NumInstances, bWriteAlphaCoverage);
}

static void RenderForegroundEditorPrimitives(FRHICommandList& RHICmdList, const FViewInfo& View, const FSceneView& EditorView, FMeshPassProcessorRenderState& DrawRenderState, FInstanceCullingManager& InstanceCullingManager, const FAnnotationSceneExtensionRenderer* AnnotationRenderer)
{
	// EditorPrimitiveColor is premultiplied with coverage in alpha.
	// Translucent top batched elements are drawn directly into the overlay, see RenderForegroundTranslucentEditorPrimitives.
	const uint32 NumInstances = 1;
	const bool bWriteAlphaCoverage = true;
	const bool bHitTesting = false;

	// Draw a first time the foreground primitive without depth test to over right depth from non-foreground editor primitives.
	{
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_Always>::GetRHI());

		View.EditorSimpleElementCollector.DrawBatchedElements(RHICmdList, DrawRenderState, EditorView, EBlendModeFilter::OpaqueAndMasked, SDPG_Foreground, NumInstances, bWriteAlphaCoverage);
		if (AnnotationRenderer)
		{
			AnnotationRenderer->DrawInPass(EAnnotationPass::EditorPrimitives, RHICmdList, DrawRenderState, EditorView, EBlendModeFilter::OpaqueAndMasked, SDPG_Foreground, NumInstances, bWriteAlphaCoverage);
		}

		DrawDynamicMeshPass(View, RHICmdList,
			[&View, &EditorView, &DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FEditorPrimitivesBasePassMeshProcessor PassMeshProcessor(
				View.Family->Scene->GetRenderScene(),
				View.GetFeatureLevel(),
				&EditorView,
				DrawRenderState,
				false,
				DynamicMeshPassContext);

			const uint64 DefaultBatchElementMask = ~0ull;

			for (int32 MeshIndex = 0; MeshIndex < View.TopViewMeshElements.Num(); MeshIndex++)
			{
				const FMeshBatch& MeshBatch = View.TopViewMeshElements[MeshIndex];
				PassMeshProcessor.AddMeshBatch(MeshBatch, DefaultBatchElementMask, nullptr);
			}
		});

		View.TopBatchedViewElements.Draw(RHICmdList, DrawRenderState, EditorView, bHitTesting, 1.0f, EBlendModeFilter::OpaqueAndMasked, NumInstances, bWriteAlphaCoverage);
	}

	// Draw a second time the foreground primitive with depth test to have proper depth test between foreground primitives.
	{
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual, true, CF_Always, SO_Keep, SO_Keep, SO_Replace, true, CF_Always, SO_Keep, SO_Keep, SO_Replace, 0, 0xFF>::GetRHI());

		DrawRenderState.SetStencilRef(FComposePrimitivesToOverlayPS::EditorStencilFlagForegroundNoDithering);
		View.EditorSimpleElementCollector.DrawBatchedElements(RHICmdList, DrawRenderState, EditorView, EBlendModeFilter::OpaqueAndMasked, SDPG_Foreground, NumInstances, bWriteAlphaCoverage);
		if (AnnotationRenderer)
		{
			AnnotationRenderer->DrawInPass(EAnnotationPass::EditorPrimitives, RHICmdList, DrawRenderState, EditorView, EBlendModeFilter::OpaqueAndMasked, SDPG_Foreground, NumInstances, bWriteAlphaCoverage);
		}

		DrawRenderState.SetStencilRef(0);
		DrawDynamicMeshPass(View, RHICmdList,
			[&View, &EditorView, &DrawRenderState](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
		{
			FEditorPrimitivesBasePassMeshProcessor PassMeshProcessor(
				View.Family->Scene->GetRenderScene(),
				View.GetFeatureLevel(),
				&EditorView,
				DrawRenderState,
				false,
				DynamicMeshPassContext);

			const uint64 DefaultBatchElementMask = ~0ull;

			for (int32 MeshIndex = 0; MeshIndex < View.TopViewMeshElements.Num(); MeshIndex++)
			{
				const FMeshBatch& MeshBatch = View.TopViewMeshElements[MeshIndex];
				PassMeshProcessor.AddMeshBatch(MeshBatch, DefaultBatchElementMask, nullptr);
			}
		});

		View.TopBatchedViewElements.Draw(RHICmdList, DrawRenderState, EditorView, bHitTesting, 1.0f, EBlendModeFilter::OpaqueAndMasked, NumInstances, bWriteAlphaCoverage);
	}
}

} //! namespace

BEGIN_SHADER_PARAMETER_STRUCT(FEditorPrimitivesPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_STRUCT_REF(FReflectionCaptureShaderData, ReflectionCapture)
	SHADER_PARAMETER_STRUCT_REF(FMobileReflectionCaptureShaderData, MobileReflectionCaptureData)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FOpaqueBasePassUniformParameters, BasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FTranslucentBasePassUniformParameters, TranslucentBasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FMobileBasePassUniformParameters, MobileBasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FAmbientLightingVolumeUniformParameters, ALV) // Static slot binding for mobile translucent materials.
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FInstanceCullingGlobalUniforms, InstanceCulling)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

static FEditorPrimitivesDrawingContext InitializeEditorPrimitivesTextures(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& SceneColor,
	const FScreenPassTexture& SceneDepth,
	const FScreenPassTexture& StableSceneDepth,
	FVector2f StableSceneDepthJitter)
{
	check(SceneColor.IsValid());
	check(SceneDepth.IsValid());
	check(StableSceneDepth.IsValid());

	const FSceneTextures& SceneTextures = View.GetSceneTextures();
	const uint32 NumMSAASamples = SceneTextures.Config.EditorPrimitiveNumSamples;
	const FCompositePrimitiveView* EditorView = &CreateCompositePrimitiveView(GraphBuilder, View, SceneColor.ViewRect, NumMSAASamples);

	// In wireframe mode, the base pass has already rendered to EditorPrimitiveColor/Depth. We check the wireframe flag rather
	// than using HasBeenProduced (as originally done here), because in split-screen debug mode, HasBeenProduced will be true
	// for the second viewport, causing this initialization to be incorrectly skipped, compositing garbage onto the screen.
	// The wireframe base pass only exists in editor builds.
	bool bProducedByPriorPass = WITH_EDITOR && View.Family->EngineShowFlags.Wireframe;
	FIntPoint Extent = SceneColor.Texture->Desc.Extent;
	FRDGTextureRef EditorPrimitiveColor = SceneTextures.EditorPrimitiveColor;
	FRDGTextureRef EditorPrimitiveDepth = SceneTextures.EditorPrimitiveDepth;

	bool bViewIsScaled = View.ViewRect.Size() != EditorView->ViewRect.Size();
	bool bSceneDepthIsScaled = SceneColor.ViewRect != SceneDepth.ViewRect;

	if (bProducedByPriorPass)
	{
		// Upscaling EditorPrimitiveColor is not supported.
		ensure(!bViewIsScaled);
	}

	// If the view is scaled, use fresh textures with the correct size for the editor viewport
	if (bViewIsScaled || bSceneDepthIsScaled)
	{
		FRDGTextureDesc EditorPrimitiveColorDesc = EditorPrimitiveColor->Desc;
		FRDGTextureDesc EditorPrimitiveDepthDesc = EditorPrimitiveDepth->Desc;

		EditorPrimitiveColorDesc.Extent = Extent;
		EditorPrimitiveDepthDesc.Extent = Extent;
		EditorPrimitiveDepthDesc.AliasableFormats.Add(PF_X24_G8); // could this go into SceneTextures?

		if (bViewIsScaled)
		{
			EditorPrimitiveColor = GraphBuilder.CreateTexture(EditorPrimitiveColorDesc, TEXT("Editor.PrimitivesColor"));
		}
		EditorPrimitiveDepth = GraphBuilder.CreateTexture(EditorPrimitiveDepthDesc, TEXT("Editor.PrimitivesDepth"));

		bProducedByPriorPass = false;
	}

	const FScreenPassTextureViewport EditorPrimitivesViewport(EditorPrimitiveColor, SceneColor.ViewRect);

	RDG_EVENT_SCOPE_STAT(GraphBuilder, EditorPrimitives, "InitializeEditorPrimitivesTextures %dx%d MSAA=%d",
						 EditorPrimitivesViewport.Rect.Width(),
						 EditorPrimitivesViewport.Rect.Height(),
						 NumMSAASamples);

	// Populate depth if a prior pass did not already do it. Always done, even when editor primitives are disabled: the textures
	// are resolved into the overlay regardless (e.g. VMI_Wireframe with a freshly allocated depth above).
	if (!bProducedByPriorPass)
	{
		PopulateDepthPass(GraphBuilder,
						  EditorView->View,
						  SceneColor,
						  StableSceneDepth,
						  EditorPrimitiveColor,
						  EditorPrimitiveDepth,
						  EditorView->ViewRect,
						  StableSceneDepthJitter,
						  NumMSAASamples);
	}

	// The editor primitive composition pass is also used when rendering VMI_WIREFRAME in order to use MSAA (editor builds only, see
	// ShouldCompositeEditorPrimitives), even when editor primitives are disabled. MeshEdges is also wireframe, but as a separate pre-pass.
	if (ShouldDrawEditorPrimitives(View.Family->EngineShowFlags) || View.Family->EngineShowFlags.MeshEdges)
	{
		FScreenPassRenderTarget EditorPrimitiveColorRT(EditorPrimitiveColor, EditorPrimitivesViewport.Rect, ERenderTargetLoadAction::ELoad);
		FScreenPassRenderTarget EditorPrimitiveDepthRT(EditorPrimitiveDepth, EditorPrimitivesViewport.Rect, ERenderTargetLoadAction::ELoad);
		ComposeMeshEdges(GraphBuilder, View, EditorPrimitiveColorRT, EditorPrimitiveDepthRT);
	}

	FEditorPrimitivesDrawingContext Result {};
	Result.EditorView = EditorView;
	Result.bCompositeAnyNonNullDepth = bProducedByPriorPass && !View.Family->EngineShowFlags.MeshEdges;
	Result.EditorPrimitiveColor = EditorPrimitiveColor;
	Result.EditorPrimitiveDepth = EditorPrimitiveDepth;

	return Result;
}

static void AddEditorTranslucentPrimitivesPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FCompositePrimitiveView& CompositeView,
	EShadingPath ShadingPath,
	FInstanceCullingManager& InstanceCullingManager,
	FRDGTextureRef RenderTarget,
	FRDGTextureRef DepthStencilSink,
	FIntRect ViewRect)
{
	const FSceneView& EditorView = CompositeView.View;
	FEditorPrimitivesPassParameters* PassParameters = GraphBuilder.AllocParameters<FEditorPrimitivesPassParameters>();
	PassParameters->View = EditorView.GetShaderParameters();
	PassParameters->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
	PassParameters->ReflectionCapture = View.ReflectionCaptureUniformBuffer;
	PassParameters->MobileReflectionCaptureData = View.MobileReflectionCaptureUniformBuffer;
	PassParameters->InstanceCulling = InstanceCullingManager.GetDummyInstanceCullingUniformBuffer();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(RenderTarget, ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		DepthStencilSink,
		ERenderTargetLoadAction::ENoAction,
		ERenderTargetLoadAction::EClear,
		FExclusiveDepthStencil::DepthNop_StencilWrite);

	if (ShadingPath == EShadingPath::Deferred)
	{
		PassParameters->TranslucentBasePass = CreateDerivedViewTranslucentBasePassUniformBuffer(GraphBuilder, View, CompositeView.ViewRect, CompositeView.PreExposure);
	}
	else
	{
		PassParameters->MobileBasePass = CreateMobileBasePassUniformBuffer(
			GraphBuilder,
			View,
			EMobileBasePass::Translucent,
			ESceneTextureSetupMode::GBuffers | ESceneTextureSetupMode::SceneDepth | ESceneTextureSetupMode::SceneDepthAux | ESceneTextureSetupMode::CustomDepth);
		PassParameters->ALV = GetAmbientLightingVolumeUniformBuffer(GraphBuilder, View);
	}

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("EditorPrimitives Translucent %dx%d (%s)", ViewRect.Width(), ViewRect.Height(), RenderTarget->Name),
		PassParameters,
		ERDGPassFlags::Raster,
		[&InstanceCullingManager, PassParameters, &View, &EditorView, ViewRect](FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

			FMeshPassProcessorRenderState DrawRenderState;
			DrawRenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthNop_StencilWrite);
			DrawRenderState.SetBlendState(TStaticBlendStateWriteMask<CW_RGBA>::GetRHI());

			RenderForegroundTranslucentEditorPrimitives(RHICmdList, View, EditorView, DrawRenderState, InstanceCullingManager);
		});
}

static void AddEditorTranslucentPrimitivesToAuthoringOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FCompositePrimitiveView& CompositeView,
	EShadingPath ShadingPath,
	FInstanceCullingManager& InstanceCullingManager,
	FAuthoringOverlay& Overlay)
{
	RDG_EVENT_SCOPE(GraphBuilder, "EditorTranslucentPrimitivesToAuthoringOverlay");

	// SetTranslucentRenderState can pick a stencil-write DSS (responsive-AA / distortion mask bits)
	// for translucent materials. Output is color-only. Bind a transient depth-stencil sink to absorb those writes.
	const FRDGTextureDesc DepthStencilSinkDesc = FRDGTextureDesc::Create2D(
		Overlay.Color.Texture->Desc.Extent,
		PF_DepthStencil,
		FClearValueBinding::DepthFar,
		TexCreate_DepthStencilTargetable,
		/* NumMips = */ 1,
		Overlay.Color.Texture->Desc.NumSamples);
	FRDGTextureRef DepthStencilSink = GraphBuilder.CreateTexture(DepthStencilSinkDesc, TEXT("Editor.TranslucentPrimitivesDSSink"));

	// Blend states accumulate coverage in the overlay's alpha, see GetEditorTranslucentOverlayBlendState and FBatchedElements::Draw.
	AddEditorTranslucentPrimitivesPass(GraphBuilder, View, CompositeView, ShadingPath, InstanceCullingManager, Overlay.Color.Texture, DepthStencilSink, Overlay.Color.ViewRect);
}

void AddEditorPrimitivePass(
	FRDGBuilder& GraphBuilder,
	const FSceneRendererBase& SceneRenderer,
	const FViewInfo& View,
	const FEditorPrimitiveInputs& Inputs,
	FInstanceCullingManager& InstanceCullingManager,
	FAuthoringOverlay& Overlay)
{
	check(Inputs.SceneColor.IsValid());
	check(Inputs.SceneDepth.IsValid());
	check(Inputs.StableSceneDepth.IsValid());
	check(Inputs.ShadingPath != EShadingPath::Num);
	check(Overlay.IsValid());
	
	FEditorPrimitivesDrawingContext Context = InitializeEditorPrimitivesTextures(GraphBuilder, View, Inputs.SceneColor, Inputs.SceneDepth, Inputs.StableSceneDepth, Inputs.StableSceneDepthJitter);

	FRDGTextureRef EditorPrimitiveColor = Context.EditorPrimitiveColor;
	FRDGTextureRef EditorPrimitiveDepth = Context.EditorPrimitiveDepth;

	const FSceneView* EditorView = &Context.EditorView->View;
	const uint32 NumMSAASamples = EditorPrimitiveColor->Desc.NumSamples;
	
	// Substrate data might not be produced in certain case (e.g., path-tracer). In such a case we force generate 
	// them with a simple clear to please validation.
	if (Substrate::IsSubstrateEnabled() && Substrate::UsesSubstrateMaterialBuffer(View.GetShaderPlatform()) && View.SubstrateViewData.SceneData->TopLayerTexture && !HasBeenProduced(View.SubstrateViewData.SceneData->TopLayerTexture))
	{
		FRDGTextureClearInfo ClearInfo;
		AddClearRenderTargetPass(GraphBuilder, View.SubstrateViewData.SceneData->TopLayerTexture, ClearInfo);
	}

	const FScreenPassTextureViewport EditorPrimitivesViewport(EditorPrimitiveColor, Inputs.SceneColor.ViewRect);

	RDG_EVENT_SCOPE_STAT(GraphBuilder, EditorPrimitives, "EditorPrimitives %dx%d MSAA=%d",
		EditorPrimitivesViewport.Rect.Width(),
		EditorPrimitivesViewport.Rect.Height(),
		NumMSAASamples);

	if (ShouldDrawEditorPrimitives(View.Family->EngineShowFlags))
	{
		const EShadingPath ShadingPath = Inputs.ShadingPath;

		// The opaque and translucent base pass uniform buffers share a static slot, so translucent primitives need their own pass.
		auto CreatePassParameters = [&](bool bTranslucent)
		{
			FEditorPrimitivesPassParameters* PassParameters = GraphBuilder.AllocParameters<FEditorPrimitivesPassParameters>();
			PassParameters->View = EditorView->GetShaderParameters();
			PassParameters->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
			PassParameters->ReflectionCapture = View.ReflectionCaptureUniformBuffer;
			PassParameters->MobileReflectionCaptureData = View.MobileReflectionCaptureUniformBuffer;
			PassParameters->InstanceCulling = InstanceCullingManager.GetDummyInstanceCullingUniformBuffer();
			PassParameters->RenderTargets[0] = FRenderTargetBinding(EditorPrimitiveColor, ERenderTargetLoadAction::ELoad);
			PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(EditorPrimitiveDepth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite);

			if (ShadingPath != EShadingPath::Deferred)
			{
				PassParameters->MobileBasePass = CreateMobileBasePassUniformBuffer(
					GraphBuilder,
					View,
					EMobileBasePass::Translucent,
					ESceneTextureSetupMode::GBuffers | ESceneTextureSetupMode::SceneDepth | ESceneTextureSetupMode::SceneDepthAux | ESceneTextureSetupMode::CustomDepth);
				PassParameters->ALV = GetAmbientLightingVolumeUniformBuffer(GraphBuilder, View);
			}
			else if (bTranslucent)
			{
				PassParameters->TranslucentBasePass = CreateDerivedViewTranslucentBasePassUniformBuffer(GraphBuilder, View, Context.EditorView->ViewRect, Context.EditorView->PreExposure);
			}
			else
			{
				PassParameters->BasePass = CreateOpaqueBasePassUniformBuffer(GraphBuilder, View, 0);
			}

			return PassParameters;
		};

		auto CreateDrawRenderState = [](FRHICommandList& RHICmdList, const FScreenPassTextureViewport& Viewport)
		{
			RHICmdList.SetViewport(Viewport.Rect.Min.X, Viewport.Rect.Min.Y, 0.0f, Viewport.Rect.Max.X, Viewport.Rect.Max.Y, 1.0f);

			FMeshPassProcessorRenderState DrawRenderState;
			DrawRenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthWrite_StencilWrite);
			DrawRenderState.SetBlendState(TStaticBlendStateWriteMask<CW_RGBA>::GetRHI());
			return DrawRenderState;
		};

		const FAnnotationSceneExtensionRenderer* AnnotationRenderer = SceneRenderer.GetSceneExtensionRendererPtr<FAnnotationSceneExtensionRenderer>();

		// Draws the editors opaque primitives
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("RenderViewEditorPrimitives %dx%d msaa=%d",
				EditorPrimitivesViewport.Rect.Width(),
				EditorPrimitivesViewport.Rect.Height(),
				NumMSAASamples),
			CreatePassParameters(false),
			ERDGPassFlags::Raster,
			[&InstanceCullingManager, &View, EditorView, EditorPrimitivesViewport, CreateDrawRenderState, AnnotationRenderer](FRHICommandList& RHICmdList)
		{
			FMeshPassProcessorRenderState DrawRenderState = CreateDrawRenderState(RHICmdList, EditorPrimitivesViewport);
			RenderEditorPrimitives(RHICmdList, View, *EditorView, DrawRenderState, InstanceCullingManager, AnnotationRenderer);
		});

		// Draws the editors world translucent primitives, below the foreground primitives
		if (View.bHasTranslucentViewMeshElements)
		{
			GraphBuilder.AddPass(
				RDG_EVENT_NAME("RenderViewEditorTranslucentPrimitives %dx%d msaa=%d",
					EditorPrimitivesViewport.Rect.Width(),
					EditorPrimitivesViewport.Rect.Height(),
					NumMSAASamples),
				CreatePassParameters(true),
				ERDGPassFlags::Raster,
				[&View, EditorView, EditorPrimitivesViewport, CreateDrawRenderState](FRHICommandList& RHICmdList)
			{
				FMeshPassProcessorRenderState DrawRenderState = CreateDrawRenderState(RHICmdList, EditorPrimitivesViewport);
				RenderTranslucentEditorPrimitives(RHICmdList, View, *EditorView, DrawRenderState);
			});
		}

		// Draws the editors foreground primitives
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("RenderViewEditorForegroundPrimitives %dx%d msaa=%d",
				EditorPrimitivesViewport.Rect.Width(),
				EditorPrimitivesViewport.Rect.Height(),
				NumMSAASamples),
			CreatePassParameters(false),
			ERDGPassFlags::Raster,
			[&InstanceCullingManager, &View, EditorView, EditorPrimitivesViewport, CreateDrawRenderState, AnnotationRenderer](FRHICommandList& RHICmdList)
		{
			FMeshPassProcessorRenderState DrawRenderState = CreateDrawRenderState(RHICmdList, EditorPrimitivesViewport);
			RenderForegroundEditorPrimitives(RHICmdList, View, *EditorView, DrawRenderState, InstanceCullingManager, AnnotationRenderer);
		});
	}

	// Resolve the editor primitives into the overlay.
	{
		FComposePrimitivesToOverlayInputs ResolveInputs;
		ResolveInputs.PrimitivesColor = EditorPrimitiveColor;
		ResolveInputs.PrimitivesDepth = EditorPrimitiveDepth;
		ResolveInputs.PrimitivesViewRect = EditorPrimitivesViewport.Rect;
		ResolveInputs.SceneDepth = Inputs.SceneDepth;
		ResolveInputs.SceneDepthJitter = FVector2f(View.TemporalJitterPixels);
		ResolveInputs.bTestAgainstSceneDepth = View.Family->EngineShowFlags.SceneCaptureCopySceneDepth;
		ResolveInputs.LensDistortionLUT = Inputs.LensDistortionLUT;
		ResolveInputs.bOpaqueEditorGizmo = View.Family->EngineShowFlags.OpaqueCompositeEditorPrimitives || View.Family->EngineShowFlags.Wireframe;
		ResolveInputs.bCompositeAnyNonNullDepth = Context.bCompositeAnyNonNullDepth;
		ResolveInputs.OccludedDitheringPatternSize = Inputs.OccludedDitheringPatternSize;
		ResolveInputs.OccludedDithering = Inputs.OccludedDithering;
		ResolveInputs.OccludedBrightness = Inputs.OccludedBrightness;
		ResolveInputs.bWriteOverlayDepth = true;

		AddComposePrimitivesToOverlayPass(GraphBuilder, View, ResolveInputs, Overlay);
	}

	// Draws the editor translucent primitives on top of the opaque scene primitives.
	// Batched elements don't set bHasTranslucentViewMeshElements, and their translucent part is only drawn by this pass.
	const bool bHasTranslucentCandidates = View.bHasTranslucentViewMeshElements
		|| View.TopBatchedViewElements.HasTranslucentPrimsToDraw()
		|| View.EditorSimpleElementCollector.HasTranslucentPrimitives(SDPG_Foreground);
	if (ShouldDrawEditorPrimitives(View.Family->EngineShowFlags) && bHasTranslucentCandidates)
	{
		AddEditorTranslucentPrimitivesToAuthoringOverlayPass(GraphBuilder, View, *Context.EditorView, Inputs.ShadingPath, InstanceCullingManager, Overlay);
	}
}

#endif
