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
namespace Private
{
namespace
{

FGeometryDraw MakePrimitiveGeometryDraw(FRDGBuilder& InGraphBuilder, TSharedRef<const FGeometryScene> InGeometryScene, int32 InPrimitiveIndex)
{
	const FGeometryScene& GeometrySceneRef = InGeometryScene.Get();

	const TConstArrayView<int32> SceneIndices = GetPrimitiveIndices(GeometrySceneRef, InPrimitiveIndex);
	if (SceneIndices.IsEmpty())
	{
		return {};
	}

	const TConstArrayView<int32> VertexStarts = GeometrySceneRef.PrimitiveVertexStarts;

	const int32 VertexStart = VertexStarts[InPrimitiveIndex];
	const int32 VertexEnd = VertexStarts.IsValidIndex(InPrimitiveIndex + 1)
		? VertexStarts[InPrimitiveIndex + 1]
		: GeometrySceneRef.Vertices.Num();

	const int32 VertexCount = VertexEnd - VertexStart;

	int32* const Indices = InGraphBuilder.AllocPODArray<int32>(SceneIndices.Num());
	for (int32 Index = 0; Index < SceneIndices.Num(); ++Index)
	{
		Indices[Index] = SceneIndices[Index] - VertexStart;
	}

	FGeometryDraw Draw(InGeometryScene);
	Draw.Vertices = TConstArrayView<FVector2f>(GeometrySceneRef.Vertices).Slice(VertexStart, VertexCount);
	Draw.Colors = TConstArrayView<FLinearColor>(GeometrySceneRef.VertexColors).Slice(VertexStart, VertexCount);
	Draw.Indices = TConstArrayView<int32>(Indices, SceneIndices.Num());

	return Draw;
}

} // Anonymous namespace
} // Private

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
		AddWireframePass_RenderThread(InGraphBuilder, SceneColorTexture, InInputs.DisplayGamma);
	}
	else
	{
		AddPrimitivePasses_RenderThread(InGraphBuilder, SceneColorTexture, bUseMSAA ? MSAASampleCount : 1, /*bWriteAlpha*/bUseMSAA, InInputs.DisplayGamma);
	}

	if (bUseMSAA)
	{
		AddMSAACompositePass_RenderThread(InGraphBuilder, SceneColorTexture, InInputs.OutputTexture, DrawParams);
	}
}

void FSlatePreviewCanvasDrawer::AddWireframePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorTexture, float InDisplayGamma)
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
		, InDisplayGamma);
}

void FSlatePreviewCanvasDrawer::AddPrimitivePasses_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorTexture, uint16 InMSAASampleCount, bool bInWriteAlpha, float InDisplayGamma)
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

	// Stencil set to NotEqual so that only the first one passes.
	FRHIDepthStencilState* const ClaimOnceState = TStaticDepthStencilState</*DepthWrite*/false, CF_Always
		, /*FrontFaceStencil*/true, CF_NotEqual, SO_Keep, SO_Keep, SO_Replace
		, /*BackFaceStencil*/true, CF_NotEqual, SO_Keep, SO_Keep, SO_Replace
		, /*StencilReadMask*/0xFF
		, /*StencilWriteMask*/0xFF>::GetRHI();

	constexpr uint8 ClaimOnceValue = 1;

	FGeometryRenderState ClaimOnceRenderState;
	ClaimOnceRenderState.BlendState = GetSceneBlendState(bInWriteAlpha);
	ClaimOnceRenderState.DepthStencilState = ClaimOnceState;
	ClaimOnceRenderState.StencilRef = ClaimOnceValue;

	// One primitive per pass, each clearing the claims the last one left.
	// Passes are not shared, as that would union primitives into each other instead of letting them blend.
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		FGeometryDraw Draw = Private::MakePrimitiveGeometryDraw(InGraphBuilder, GeometryScene, PrimitiveIndex);
		Draw.ColorScale = FLinearColor(1.f, 1.f, 1.f, DrawParams.GlobalOpacity);

		AddGeometryPass_RenderThread(InGraphBuilder
			, RDG_EVENT_NAME("DoodlePreview")
			, Draw
			, InSceneColorTexture
			, StencilTexture
			, ClaimOnceRenderState
			, DrawParams
			, InDisplayGamma);
	}
}

} // UE::Doodle
