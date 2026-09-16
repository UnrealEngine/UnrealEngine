// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawer.h"
#include "BatchedElements.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DoodleLog.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "DoodleViewFunctions.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoScene.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "MeshPassProcessor.h"
#include "Misc/EnumerateRange.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"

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

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
			&& !IsConsolePlatform(Parameters.Platform)
			&& !IsMobilePlatform(Parameters.Platform);
	}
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
	const bool bDebugWireframe = IsDebugWireframeEnabled();
	const bool bUseMSAA = MSAASampleCount > 1 && !bDebugWireframe && RHISupportsMSAA(GMaxRHIShaderPlatform);

	FRDGTexture* SceneColorTexture = InInputs.OutputTexture;
	if (bUseMSAA)
	{
		SceneColorTexture = CreateSceneColorMSAA(InGraphBuilder, InInputs.OutputTexture, MSAASampleCount);
	}

	{
		TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
		const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

		// Nothing tests this, but Metal hangs drawing into a multisampled target with none bound. See UE-217933
		FRDGTexture* const CoverageStencil = CreateMSAACoverageStencil(InGraphBuilder, SceneColorTexture, bUseMSAA ? MSAASampleCount : 1);
		const FSceneView* const ProxyView = CreateProxySceneView(InGraphBuilder, DrawParams);

		FMeshPassProcessorRenderState RenderState;
		RenderState.SetDepthStencilState(TStaticDepthStencilState</*DepthWrite*/false, CF_Always>::GetRHI());

		const float Gamma = 1.f / GetDisplayGamma();

		if (bDebugWireframe)
		{
			FBatchedElements* const BatchedElements = InGraphBuilder.AllocObject<FBatchedElements>();
			AddPrimitivesWireframe_RenderThread(BatchedElements, GeometrySceneRef, DrawParams);

			AddBatchedElementsPass_RenderThread(InGraphBuilder
				, RDG_EVENT_NAME("DoodleSceneWireframe")
				, BatchedElements
				, SceneColorTexture
				, CoverageStencil
				, RenderState
				, ProxyView
				, DrawParams
				, Gamma);
		}
		else
		{
			const ESimpleElementBlendMode BlendMode = bUseMSAA ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent;
			const int32 PrimitiveCount = GeometrySceneRef.PrimitiveVertexStarts.Num();

			// A batch can address a limited number vertices, so the scene is drawn as runs of primitives that fit one batch.
			// A run gets its own batch and its own pass, which restarts the batch vertex indices, and is what keeps the draw order.
			for (int32 FirstPrimitive = 0; FirstPrimitive < PrimitiveCount;)
			{
				const int32 BatchPrimitiveCount = GetBatchPrimitiveCount(GeometrySceneRef, FirstPrimitive, bWarnedLargePrimitive);

				FBatchedElements* const BatchedElements = InGraphBuilder.AllocObject<FBatchedElements>();
				AddPrimitives_RenderThread(BatchedElements, GeometrySceneRef, DrawParams, BlendMode, FirstPrimitive, BatchPrimitiveCount);

				AddBatchedElementsPass_RenderThread(InGraphBuilder
					, RDG_EVENT_NAME("DoodleScene")
					, BatchedElements
					, SceneColorTexture
					, CoverageStencil
					, RenderState
					, ProxyView
					, DrawParams
					, Gamma);

				FirstPrimitive += BatchPrimitiveCount;
			}
		}
	}

	if (bUseMSAA)
	{
		AddMSAACompositePass_RenderThread(InGraphBuilder, SceneColorTexture, InInputs.OutputTexture, DrawParams);
	}

	AddSelectionOutlinePass_RenderThread(InGraphBuilder, InInputs.OutputTexture, bUseMSAA ? MSAASampleCount : 1);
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

	FRDGTexture* const SelectionMaskMSAA = InGraphBuilder.CreateTexture(MaskDesc, InMSAASampleCount > 1 ? TEXT("DoodleSelectionMaskMS") : TEXT("DoodleSelectionMask"));
	AddClearRenderTargetPass(InGraphBuilder, SelectionMaskMSAA);

	{
		TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
		const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

		// Nothing tests this, but Metal hangs drawing into a multisampled target with none bound. See UE-217933
		FRDGTexture* const CoverageStencil = CreateMSAACoverageStencil(InGraphBuilder, SelectionMaskMSAA, InMSAASampleCount);
		const FSceneView* const ProxyView = CreateProxySceneView(InGraphBuilder, DrawParams);

		FMeshPassProcessorRenderState RenderState;
		RenderState.SetDepthStencilState(TStaticDepthStencilState</*DepthWrite*/false, CF_Always>::GetRHI());

		constexpr float Gamma = 1.f;

		// Drawn as runs that each fit one batch, in the same way the scene is
		for (int32 FirstSelected = 0; FirstSelected < SelectedPrimitives.Num();)
		{
			const int32 BatchSelectedCount = GetBatchSelectedCount(GeometrySceneRef, SelectedPrimitives, FirstSelected, bWarnedLargePrimitive);

			FBatchedElements* const BatchedElements = InGraphBuilder.AllocObject<FBatchedElements>();
			AddSelectedPrimitives_RenderThread(BatchedElements, GeometrySceneRef, DrawParams, SelectedPrimitives, FirstSelected, BatchSelectedCount);

			AddBatchedElementsPass_RenderThread(InGraphBuilder
				, RDG_EVENT_NAME("DoodleSelectionMask")
				, BatchedElements
				, SelectionMaskMSAA
				, CoverageStencil
				, RenderState
				, ProxyView
				, DrawParams
				, Gamma);

			FirstSelected += BatchSelectedCount;
		}
	}

	FRDGTexture* const SelectionMask = InMSAASampleCount > 1
		? AddMSAAMaskResolvePass_RenderThread(InGraphBuilder, SelectionMaskMSAA, DrawParams)
		: SelectionMaskMSAA;

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	const TShaderMapRef<Private::FDoodleOutlinePS> PixelShader(GlobalShaderMap);

	Private::FDoodleOutlinePS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleOutlinePS::FParameters>();
	Parameters->MaskTexture      = SelectionMask;
	Parameters->MaskSampler      = TStaticSamplerState<SF_Bilinear>::GetRHI();
	Parameters->TexelSize        = FVector2f::UnitVector / FVector2f(Extent);
	Parameters->OutlineColor     = DrawParams.SelectionOutlineColor;
	Parameters->OutlineThickness = DrawParams.SelectionOutlineThickness;
	Parameters->DisplayGamma     = GetDisplayGamma();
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
