// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawer.h"
#include "BatchedElements.h"
#include "CanvasTypes.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DoodleLog.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "DoodleViewFunctions.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoScene.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "Misc/EnumerateRange.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"
#include "UnrealClient.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

class FDoodleOutlinePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDoodleOutlinePS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleOutlinePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MaskTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, MaskSampler)
		SHADER_PARAMETER(FLinearColor, OutlineColor)
		SHADER_PARAMETER(int32, OutlineThickness)
		SHADER_PARAMETER(FVector2f, TexelSize)
		SHADER_PARAMETER(float, DisplayGamma)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDoodleOutlinePS, "/Plugin/Doodle/Private/DoodleOutline.usf", "MainPS", SF_Pixel);

} // Anonymous namespace
} // Private

void FSlateCanvasDrawer::SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives)
{
	SelectedPrimitives = MoveTemp(InSelectedPrimitives);
}

void FSlateCanvasDrawer::Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs)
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

	FRenderTarget* const RenderTarget = CreateCanvasRenderTarget(InGraphBuilder, SceneColorTexture, DrawParams.CanvasRect);

	FCanvas* const Canvas = InGraphBuilder.AllocObject<FCanvas>(RenderTarget, /*HitProxyConsumer*/nullptr, FGameTime(), GMaxRHIShaderPlatform, /*DPIScale*/DrawParams.DPIScale);

	Canvas->SetRenderTargetRect(DrawParams.CanvasRect);
	Canvas->SetRenderTargetScissorRect(DrawParams.ClippingRect);

	{
		TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
		const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

		if (bDebugWireframe)
		{
			AddPrimitivesWireframe_RenderThread(Canvas->GetBatchedElements(FCanvas::ET_Line), GeometrySceneRef, DrawParams);
			Canvas->Flush_RenderThread(InGraphBuilder, true);
		}
		else
		{
			// A batch can address a limited number vertices, so the scene is drawn as runs of primitives that fit one batch.
			// Flushing between runs restarts the batch vertex indices, which is what keeps the draw order.
			const ESimpleElementBlendMode BlendMode = bUseMSAA ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent;
			const int32 PrimitiveCount = GeometrySceneRef.PrimitiveVertexStarts.Num();

			for (int32 FirstPrimitive = 0; FirstPrimitive < PrimitiveCount;)
			{
				const int32 BatchPrimitiveCount = GetBatchPrimitiveCount(GeometrySceneRef, FirstPrimitive, bWarnedLargePrimitive);

				AddPrimitives_RenderThread(Canvas->GetBatchedElements(FCanvas::ET_Triangle), GeometrySceneRef, DrawParams, BlendMode, FirstPrimitive, BatchPrimitiveCount);
				Canvas->Flush_RenderThread(InGraphBuilder, true);

				FirstPrimitive += BatchPrimitiveCount;
			}
		}
	}

	AddSelectionOutlinePass_RenderThread(InGraphBuilder, SceneColorTexture, bUseMSAA ? MSAASampleCount : 1);

	if (bUseMSAA)
	{
		AddMSAACompositePasses_RenderThread(InGraphBuilder, SceneColorMSAA, InInputs.OutputTexture, DrawParams);
	}
}

void FSlateCanvasDrawer::AddSelectionOutlinePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount)
{
	if (SelectedPrimitives.IsEmpty() || !DrawParams.bDrawSelectionOutline)
	{
		return;
	}

	const FIntPoint Extent = InOutputTexture->Desc.Extent;

	const FRDGTextureDesc MaskDesc = FRDGTextureDesc::Create2D(Extent
		, PF_R8
		, FClearValueBinding::Black
		, TexCreate_RenderTargetable | TexCreate_ShaderResource
		, /*NumMips*/1
		, InMSAASampleCount);

	const FRDGTextureMSAA SelectionMaskMSAA = InMSAASampleCount > 1
		? CreateTextureMSAA(InGraphBuilder, MaskDesc, TEXT("DoodleSelectionMaskMS"), TEXT("DoodleSelectionMaskResolve"), TexCreate_None)
		: FRDGTextureMSAA(InGraphBuilder.CreateTexture(MaskDesc, TEXT("DoodleSelectionMask")));

	AddClearRenderTargetPass(InGraphBuilder, SelectionMaskMSAA.Target);

	FRenderTarget* const RenderTarget = CreateCanvasRenderTarget(InGraphBuilder, SelectionMaskMSAA.Target, DrawParams.CanvasRect);

	FCanvas* const Canvas = InGraphBuilder.AllocObject<FCanvas>(RenderTarget, /*HitProxyConsumer*/nullptr, FGameTime(), GMaxRHIShaderPlatform, /*DPIScale*/DrawParams.DPIScale);
	Canvas->SetRenderTargetRect(DrawParams.CanvasRect);
	Canvas->SetRenderTargetScissorRect(DrawParams.ClippingRect);

	{
		TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
		const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

		// Drawn as runs that each fit one batch, in the same way the scene is
		for (int32 FirstSelected = 0; FirstSelected < SelectedPrimitives.Num();)
		{
			const int32 BatchSelectedCount = GetBatchSelectedCount(GeometrySceneRef, SelectedPrimitives, FirstSelected, bWarnedLargePrimitive);

			AddSelectedPrimitives_RenderThread(Canvas->GetBatchedElements(FCanvas::ET_Triangle), GeometrySceneRef, DrawParams, SelectedPrimitives, FirstSelected, BatchSelectedCount);
			Canvas->Flush_RenderThread(InGraphBuilder, true);

			FirstSelected += BatchSelectedCount;
		}
	}

	// Resolve MSAA pass (only if the textures are actually different)
	if (SelectionMaskMSAA.IsSeparate())
	{
		FRenderTargetParameters* const ResolveParams = InGraphBuilder.AllocParameters<FRenderTargetParameters>();
		ResolveParams->RenderTargets[0] = FRenderTargetBinding(SelectionMaskMSAA.Target, SelectionMaskMSAA.Resolve, ERenderTargetLoadAction::ELoad);
		ResolveParams->RenderTargets.ResolveRect = FResolveRect(DrawParams.ClippingRect);

		InGraphBuilder.AddPass(RDG_EVENT_NAME("DoodleSelectionMaskMSAAResolve"), ResolveParams, ERDGPassFlags::Raster,
			[](FRDGAsyncTask, FRHICommandList&)
			{
			});
	}

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	const TShaderMapRef<Private::FDoodleOutlinePS> PixelShader(GlobalShaderMap);

	Private::FDoodleOutlinePS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleOutlinePS::FParameters>();
	Parameters->MaskTexture      = SelectionMaskMSAA.Resolve;
	Parameters->MaskSampler      = TStaticSamplerState<SF_Bilinear>::GetRHI();
	Parameters->TexelSize        = FVector2f::UnitVector / FVector2f(Extent);
	Parameters->OutlineColor     = DrawParams.SelectionOutlineColor;
	Parameters->OutlineThickness = DrawParams.SelectionOutlineThickness;
	Parameters->DisplayGamma     = RenderTarget->GetDisplayGamma();
	Parameters->RenderTargets[0] = FRenderTargetBinding(InOutputTexture, ERenderTargetLoadAction::ELoad);

	FRHIBlendState* const PremultipliedAlpha = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	const FScreenPassTextureViewport MaskViewport(Extent, DrawParams.ClippingRect);
	const FScreenPassTextureViewport OutputViewport(Extent, DrawParams.ClippingRect);

	AddDrawScreenPass(InGraphBuilder
		, RDG_EVENT_NAME("DoodleSelectionOutline")
		, FScreenPassViewInfo()
		, OutputViewport
		, MaskViewport
		, VertexShader
		, PixelShader
		, PremultipliedAlpha
		, Parameters);
}

} // UE::Doodle
