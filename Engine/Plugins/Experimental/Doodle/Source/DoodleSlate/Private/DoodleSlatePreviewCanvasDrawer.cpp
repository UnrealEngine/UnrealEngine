// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleSlatePreviewCanvasDrawer.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "DoodleSlateStrokePreview.h"
#include "Geometry/DoodleGeoScene.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

namespace UE::Doodle
{

FSlatePreviewCanvasDrawer::FSlatePreviewCanvasDrawer(TSharedRef<FSlateStrokePreview> InStrokePreview)
	: StrokePreview(MoveTemp(InStrokePreview))
{
}

void FSlatePreviewCanvasDrawer::Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs)
{
	const bool bHasStroke = StrokePreview->HasStroke_RenderThread();
	if (!InInputs.OutputTexture || DrawParams.ClippingRect.Area() <= 0 || (GeometryScene->VertexCount <= 0 && !bHasStroke))
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(InGraphBuilder, DoodleCanvas, "DoodlePreviewCanvas");

	// The preview ignores the debug wireframe, since the stroke preview has no triangles to show as one
	const uint16 MSAASampleCount = GetMSAASampleCount();
	const bool bUseMSAA = MSAASampleCount > 1 && RHISupportsMSAA(GMaxRHIShaderPlatform);

	FRDGTexture* SceneColorTexture = InInputs.OutputTexture;
	if (bUseMSAA)
	{
		SceneColorTexture = CreateSceneColor(InGraphBuilder, InInputs.OutputTexture, MSAASampleCount);
	}

	AddPrimitivesPass_RenderThread(InGraphBuilder, SceneColorTexture, bUseMSAA ? MSAASampleCount : 1, InInputs.DisplayGamma);

	if (bHasStroke)
	{
		StrokePreview->AddPass_RenderThread(InGraphBuilder, SceneColorTexture, DrawParams, InInputs.DisplayGamma);
	}

	if (bUseMSAA)
	{
		// The preview always draws opaque
		constexpr float Opacity = 1.f;
		AddMSAACompositePass_RenderThread(InGraphBuilder, SceneColorTexture, InInputs.OutputTexture, DrawParams, Opacity);
	}
}

void FSlatePreviewCanvasDrawer::AddPrimitivesPass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorTexture, uint16 InMSAASampleCount, float InDisplayGamma)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	const int32 PrimitiveCount = GeometrySceneRef.PrimitiveCount;
	if (PrimitiveCount <= 0)
	{
		return;
	}

	FGeometryRenderState RenderState;
	RenderState.BlendState = GetSceneBlendState();
	RenderState.DepthStencilState = GetPrimitiveDepthStencilState();
	RenderState.DepthPrimitiveCount = PrimitiveCount;

	FGeometryDraw Draw;
	Draw.ChunkBuffers = GetGeometrySceneBuffers_RenderThread(InGraphBuilder.RHICmdList);
	Draw.PrimitiveTransforms = GetPrimitiveTransformsBuffer_RenderThread(InGraphBuilder.RHICmdList);
	Draw.Ranges = MakeSceneIndexRanges(InGraphBuilder, GeometrySceneRef);

	AddGeometryPass_RenderThread(InGraphBuilder
		, RDG_EVENT_NAME("DoodlePreview")
		, Draw
		, InSceneColorTexture
		, CreatePrimitiveDepth(InGraphBuilder, InSceneColorTexture, InMSAASampleCount)
		, RenderState
		, DrawParams
		, InDisplayGamma);
}

} // UE::Doodle
