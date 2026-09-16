// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlatePreviewCanvasDrawer.h"
#include "BatchedElements.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "Geometry/DoodleGeoScene.h"
#include "MeshPassProcessor.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"

namespace UE::Doodle
{

void FSlatePreviewCanvasDrawer::Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs)
{
	if (!InInputs.OutputTexture || DrawParams.CanvasRect.Area() <= 0 || GeometryScene->Vertices.IsEmpty())
	{
		return;
	}

	const uint16 MSAASampleCount = GetMSAASampleCount();
	const bool bDebugWireframe   = IsDebugWireframeEnabled();

	const bool bUseMSAA = MSAASampleCount > 1 && !bDebugWireframe && RHISupportsMSAA(GMaxRHIShaderPlatform);

	FRDGTexture* SceneColorTexture = InInputs.OutputTexture;
	if (bUseMSAA)
	{
		SceneColorTexture = CreateSceneColorMSAA(InGraphBuilder, InInputs.OutputTexture, MSAASampleCount);
	}

	if (bDebugWireframe)
	{
		AddWireframePass_RenderThread(InGraphBuilder, SceneColorTexture);
	}
	else
	{
		AddPrimitivePasses_RenderThread(InGraphBuilder, SceneColorTexture, bUseMSAA ? MSAASampleCount : 1, bUseMSAA ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent);
	}

	if (bUseMSAA)
	{
		AddMSAACompositePass_RenderThread(InGraphBuilder, SceneColorTexture, InInputs.OutputTexture, DrawParams);
	}
}

void FSlatePreviewCanvasDrawer::AddWireframePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorTexture)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	FBatchedElements* const BatchedElements = InGraphBuilder.AllocObject<FBatchedElements>();
	AddPrimitivesWireframe_RenderThread(BatchedElements, GeometrySceneRef, DrawParams);

	FMeshPassProcessorRenderState RenderState;
	RenderState.SetDepthStencilState(TStaticDepthStencilState</*DepthWrite*/false, CF_Always>::GetRHI());

	AddBatchedElementsPass_RenderThread(InGraphBuilder
		, RDG_EVENT_NAME("DoodlePreviewWireframe")
		, BatchedElements
		, InSceneColorTexture
		, /*StencilTexture*/nullptr
		, RenderState
		, CreateProxySceneView(InGraphBuilder, DrawParams)
		, DrawParams
		, 1.f / GetDisplayGamma());
}

void FSlatePreviewCanvasDrawer::AddPrimitivePasses_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorTexture, uint16 InMSAASampleCount, ESimpleElementBlendMode InBlendMode)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	const int32 PrimitiveCount = GeometrySceneRef.PrimitiveVertexStarts.Num();
	if (PrimitiveCount <= 0)
	{
		return;
	}

	// Sample count has to match the color it gates, so that a sample is claimed by the same fragment that colors it
	const FRDGTextureDesc StencilDesc = FRDGTextureDesc::Create2D(InSceneColorTexture->Desc.Extent
		, PF_DepthStencil
		, FClearValueBinding::DepthZero
		, TexCreate_DepthStencilTargetable
		, /*NumMips*/1
		, InMSAASampleCount);

	FRDGTexture* const StencilTexture = InGraphBuilder.CreateTexture(StencilDesc, TEXT("DoodlePreviewStencil"));

	const FSceneView* const ProxyView = CreateProxySceneView(InGraphBuilder, DrawParams);

	// Stencil set to NotEqual so that only the first one passes.
	FRHIDepthStencilState* const ClaimOnceState = TStaticDepthStencilState</*DepthWrite*/false, CF_Always
		, /*FrontFaceStencil*/true, CF_NotEqual, SO_Keep, SO_Keep, SO_Replace
		, /*BackFaceStencil*/true, CF_NotEqual, SO_Keep, SO_Keep, SO_Replace
		, /*StencilReadMask*/0xFF
		, /*StencilWriteMask*/0xFF>::GetRHI();

	constexpr uint8 ClaimOnceValue = 1;

	// The blend state is not set here, as FBatchedElements overrides it from the blend mode of the elements it draws
	FMeshPassProcessorRenderState ClaimOnceRenderState;
	ClaimOnceRenderState.SetDepthStencilState(ClaimOnceState);
	ClaimOnceRenderState.SetStencilRef(ClaimOnceValue);

	const float Gamma = 1.f / GetDisplayGamma();

	// One primitive per pass, each clearing the claims the last one left.
	// Passes are not shared, as that would union primitives into each other instead of letting them blend.
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		WarnIfPrimitiveExceedsBatch(GeometrySceneRef, PrimitiveIndex, bWarnedLargePrimitive);

		FBatchedElements* const BatchedElements = InGraphBuilder.AllocObject<FBatchedElements>();
		AddPrimitives_RenderThread(BatchedElements, GeometrySceneRef, DrawParams, InBlendMode, PrimitiveIndex, /*PrimitiveCount*/1);

		AddBatchedElementsPass_RenderThread(InGraphBuilder
			, RDG_EVENT_NAME("DoodlePreview")
			, BatchedElements
			, InSceneColorTexture
			, StencilTexture
			, ClaimOnceRenderState
			, ProxyView
			, DrawParams
			, Gamma);
	}
}

} // UE::Doodle
