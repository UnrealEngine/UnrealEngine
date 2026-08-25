// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlatePreviewCanvasDrawer.h"
#include "BatchedElements.h"
#include "CanvasTypes.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "Geometry/DoodleGeoScene.h"
#include "MeshPassProcessor.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "UnrealClient.h"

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

	FRDGTextureMSAA SceneColorMSAA;
	FRDGTexture* SceneColorTexture = InInputs.OutputTexture;
	if (bUseMSAA)
	{
		SceneColorMSAA = CreateSceneColorMSAA(InGraphBuilder, InInputs.OutputTexture, MSAASampleCount);
		SceneColorTexture = SceneColorMSAA.Target;
	}

	FRenderTarget& RenderTarget = *CreateCanvasRenderTarget(InGraphBuilder, SceneColorTexture, DrawParams.CanvasRect);
	if (bDebugWireframe)
	{
		AddWireframePass_RenderThread(InGraphBuilder, RenderTarget);
	}
	else
	{
		AddPrimitivePasses_RenderThread(InGraphBuilder, SceneColorTexture, RenderTarget, bUseMSAA ? MSAASampleCount : 1, bUseMSAA ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent);
	}

	if (bUseMSAA)
	{
		AddMSAACompositePasses_RenderThread(InGraphBuilder, SceneColorMSAA, InInputs.OutputTexture, DrawParams);
	}
}

void FSlatePreviewCanvasDrawer::AddWireframePass_RenderThread(FRDGBuilder& InGraphBuilder, FRenderTarget& InRenderTarget)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	FCanvas* const Canvas = InGraphBuilder.AllocObject<FCanvas>(&InRenderTarget, /*HitProxyConsumer*/nullptr, FGameTime(), GMaxRHIShaderPlatform, /*DPIScale*/DrawParams.DPIScale);
	Canvas->SetRenderTargetRect(DrawParams.CanvasRect);
	Canvas->SetRenderTargetScissorRect(DrawParams.ClippingRect);

	AddPrimitivesWireframe_RenderThread(Canvas->GetBatchedElements(FCanvas::ET_Line), GeometrySceneRef, DrawParams);
	Canvas->Flush_RenderThread(InGraphBuilder, true);
}

void FSlatePreviewCanvasDrawer::AddPrimitivePasses_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorTexture, const FRenderTarget& InRenderTarget, uint16 InMSAASampleCount, ESimpleElementBlendMode InBlendMode)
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

	const FIntRect CanvasRect = DrawParams.CanvasRect;
	const FIntRect ProxyViewRect(0, 0, CanvasRect.Width(), CanvasRect.Height());
	const FMatrix ViewProjection = FScaleMatrix(DrawParams.DPIScale) * FCanvas::CalcBaseTransform2D(CanvasRect.Width(), CanvasRect.Height());
	const FSceneView* const ProxyView = InGraphBuilder.AllocObject<FSceneView>(FBatchedElements::CreateProxySceneView(ViewProjection, ProxyViewRect, GMaxRHIShaderPlatform));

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

	const float Gamma = 1.f / InRenderTarget.GetDisplayGamma();

	// One primitive per pass, each clearing the claims the last one left.
	// Passes are not shared, as that would union primitives into each other instead of letting them blend.
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		WarnIfPrimitiveExceedsBatch(GeometrySceneRef, PrimitiveIndex, bWarnedLargePrimitive);

		FBatchedElements* const BatchedElements = InGraphBuilder.AllocObject<FBatchedElements>();
		AddPrimitives_RenderThread(BatchedElements, GeometrySceneRef, DrawParams, InBlendMode, PrimitiveIndex, /*PrimitiveCount*/1);

		FRenderTargetParameters* const PassParams = InGraphBuilder.AllocParameters<FRenderTargetParameters>();
		PassParams->RenderTargets[0] = FRenderTargetBinding(InSceneColorTexture, ERenderTargetLoadAction::ELoad);
		PassParams->RenderTargets.DepthStencil = FDepthStencilBinding(StencilTexture
			, ERenderTargetLoadAction::ENoAction
			, ERenderTargetLoadAction::EClear
			, FExclusiveDepthStencil::DepthNop_StencilWrite);

		InGraphBuilder.AddPass(RDG_EVENT_NAME("DoodlePreview"), PassParams, ERDGPassFlags::Raster,
			[BatchedElements, ProxyView, ClaimOnceRenderState, CanvasRect, ClippingRect=DrawParams.ClippingRect, Gamma](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				RHICmdList.SetViewport(static_cast<float>(CanvasRect.Min.X), static_cast<float>(CanvasRect.Min.Y), 0.f, static_cast<float>(CanvasRect.Max.X), static_cast<float>(CanvasRect.Max.Y), 1.f);
				RHICmdList.SetScissorRect(true, ClippingRect.Min.X, ClippingRect.Min.Y, ClippingRect.Max.X, ClippingRect.Max.Y);
				BatchedElements->Draw(RHICmdList, ClaimOnceRenderState, *ProxyView, /*bHitTesting*/false, Gamma);
			});
	}
}

} // UE::Doodle
