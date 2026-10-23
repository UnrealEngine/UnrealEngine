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
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "MeshPassProcessor.h"
#include "Misc/EnumerateRange.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

bool bSlateCacheScene = true;
FAutoConsoleVariableRef CVarSlateCacheScene(TEXT("Doodle.Slate.CacheScene")
	, bSlateCacheScene
	, TEXT("Draws the canvas scene into a cache texture the size of the window, and only draws it again when the scene changes")
	, ECVF_RenderThreadSafe);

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

void FSlateCanvasDrawer::ReleaseSceneCache_RenderThread()
{
	SceneCache.SafeRelease();
}

void FSlateCanvasDrawer::Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs)
{
	if (!InInputs.OutputTexture || DrawParams.CanvasRect.Area() <= 0 || GeometryScene->Vertices.IsEmpty())
	{
		SceneCache.SafeRelease();
		return;
	}

	RDG_EVENT_SCOPE_STAT(InGraphBuilder, DoodleCanvas, "DoodleCanvas");

	const uint16 MSAASampleCount = GetMSAASampleCount();
	const bool bDebugWireframe = IsDebugWireframeEnabled();
	const bool bUseMSAA = MSAASampleCount > 1 && !bDebugWireframe && RHISupportsMSAA(GMaxRHIShaderPlatform);

	// Wireframe lines don't write alpha, so they can't be composited from the cache
	const bool bUseSceneCache = Private::bSlateCacheScene && !bDebugWireframe;

	FRDGTexture* SceneTexture = InInputs.OutputTexture;
	bool bDrawScene = true;
	if (bUseSceneCache)
	{
		SceneTexture = GetSceneCache_RenderThread(InGraphBuilder, InInputs, bUseMSAA ? MSAASampleCount : 1, bDrawScene);
	}
	else
	{
		SceneCache.SafeRelease();
	}

	FRDGTexture* SceneColorTexture = SceneTexture;
	if (bDrawScene && bUseMSAA)
	{
		SceneColorTexture = CreateSceneColorMSAA(InGraphBuilder, SceneTexture, MSAASampleCount);
	}

	if (bDrawScene)
	{
		TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
		const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

		if (bDebugWireframe)
		{
			FMeshPassProcessorRenderState RenderState;
			RenderState.SetDepthStencilState(TStaticDepthStencilState</*DepthWrite*/false, CF_Always>::GetRHI());

			FBatchedElements* const BatchedElements = InGraphBuilder.AllocObject<FBatchedElements>();
			AddPrimitivesWireframe_RenderThread(BatchedElements, GeometrySceneRef, PrimitiveTransforms, DrawParams);

			AddBatchedElementsPass_RenderThread(InGraphBuilder
				, RDG_EVENT_NAME("DoodleSceneWireframe")
				, BatchedElements
				, SceneColorTexture
				, RenderState
				, CreateProxySceneView(InGraphBuilder, DrawParams)
				, DrawParams
				, InInputs.DisplayGamma);
		}
		else
		{
			FGeometryRenderState RenderState;
			RenderState.BlendState = GetSceneBlendState();
			RenderState.DepthStencilState = GetPrimitiveDepthStencilState();
			RenderState.DepthPrimitiveCount = GeometrySceneRef.PrimitiveVertexStarts.Num();

			FGeometryDraw Draw;
			Draw.Buffers = GetGeometrySceneBuffers_RenderThread(InGraphBuilder.RHICmdList);
			Draw.PrimitiveTransforms = GetPrimitiveTransformsBuffer_RenderThread(InGraphBuilder.RHICmdList);
			Draw.EraseBuffers = GetGeometryEraseBuffers_RenderThread(InGraphBuilder.RHICmdList);
			Draw.Ranges = MakeSceneIndexRanges(InGraphBuilder, GeometrySceneRef);
			Draw.ColorScale = FLinearColor(1.f, 1.f, 1.f, DrawParams.GlobalOpacity);

			AddGeometryPass_RenderThread(InGraphBuilder
				, RDG_EVENT_NAME("DoodleScene")
				, Draw
				, SceneColorTexture
				, CreatePrimitiveDepth(InGraphBuilder, SceneColorTexture, bUseMSAA ? MSAASampleCount : 1)
				, RenderState
				, DrawParams
				, InInputs.DisplayGamma);
		}
	}

	if (bDrawScene && bUseMSAA)
	{
		AddMSAACompositePass_RenderThread(InGraphBuilder, SceneColorTexture, SceneTexture, DrawParams);
	}

	if (bUseSceneCache)
	{
		AddSceneCacheCompositePass_RenderThread(InGraphBuilder, SceneTexture, InInputs.OutputTexture);
	}

	AddSelectionOutlinePass_RenderThread(InGraphBuilder, InInputs.OutputTexture, bUseMSAA ? MSAASampleCount : 1, InInputs.DisplayGamma);
}

FRDGTexture* FSlateCanvasDrawer::GetSceneCache_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs, uint16 InSampleCount, bool& bOutDrawScene)
{
	const FIntPoint Extent = InInputs.OutputTexture->Desc.Extent;

	const bool bResized = !SceneCache.IsValid() || SceneCache->GetDesc().Extent != Extent;
	if (bResized)
	{
		const FRDGTextureDesc CacheDesc = FRDGTextureDesc::Create2D(Extent
			, PF_FloatRGBA
			, FClearValueBinding::Transparent
			, TexCreate_RenderTargetable | TexCreate_ShaderResource);

		SceneCache = AllocatePooledTexture(CacheDesc, TEXT("DoodleSceneCache"));
	}

	FRDGTexture* const SceneCacheTexture = InGraphBuilder.RegisterExternalTexture(SceneCache);

	const FSceneCacheKey CacheKey
		{
			.DrawChangeId = DrawChangeId,
			.SampleCount = InSampleCount,
			.DisplayGamma = InInputs.DisplayGamma
		};

	bOutDrawScene = bResized || CacheKey != SceneCacheKey;
	if (bOutDrawScene)
	{
		AddClearRenderTargetPass(InGraphBuilder, SceneCacheTexture, FLinearColor::Transparent);
		SceneCacheKey = CacheKey;
	}

	return SceneCacheTexture;
}

void FSlateCanvasDrawer::AddSceneCacheCompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneCache, FRDGTexture* InOutputTexture)
{
	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	const TShaderMapRef<FCopyRectPS> PixelShader(GlobalShaderMap);

	FCopyRectPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
	Parameters->InputTexture     = InSceneCache;
	Parameters->InputSampler     = TStaticSamplerState<SF_Point>::GetRHI();
	Parameters->RenderTargets[0] = FRenderTargetBinding(InOutputTexture, ERenderTargetLoadAction::ELoad);

	FRHIBlendState* const PremultipliedAlpha = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	const FScreenPassTextureViewport CacheViewport(InSceneCache->Desc.Extent, DrawParams.ClippingRect);
	const FScreenPassTextureViewport OutputViewport(InOutputTexture->Desc.Extent, DrawParams.ClippingRect);

	AddDrawScreenPass(InGraphBuilder
		, RDG_EVENT_NAME("DoodleSceneCacheComposite")
		, FScreenPassViewInfo()
		, OutputViewport
		, CacheViewport
		, VertexShader
		, PixelShader
		, PremultipliedAlpha
		, Parameters);
}

void FSlateCanvasDrawer::AddSelectionOutlinePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount, float InDisplayGamma)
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

		FGeometryRenderState RenderState;
		RenderState.BlendState = TStaticBlendState<>::GetRHI();
		RenderState.DepthStencilState = TStaticDepthStencilState</*DepthWrite*/false, CF_Always>::GetRHI();

		FGeometryDraw Draw;
		Draw.Buffers = GetGeometrySceneBuffers_RenderThread(InGraphBuilder.RHICmdList);
		Draw.PrimitiveTransforms = GetPrimitiveTransformsBuffer_RenderThread(InGraphBuilder.RHICmdList);
		Draw.EraseBuffers = GetGeometryEraseBuffers_RenderThread(InGraphBuilder.RHICmdList);
		Draw.Ranges = MakePrimitiveIndexRanges(InGraphBuilder, GeometrySceneRef, SelectedPrimitives);
		Draw.ColorScale = FLinearColor::Transparent;
		Draw.ColorOffset = FLinearColor::White;

		constexpr float DisplayGamma = 1.f;

		AddGeometryPass_RenderThread(InGraphBuilder
			, RDG_EVENT_NAME("DoodleSelectionMask")
			, Draw
			, SelectionMaskMSAA
			, CoverageStencil
			, RenderState
			, DrawParams
			, DisplayGamma);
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
	Parameters->DisplayGamma     = InDisplayGamma;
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
