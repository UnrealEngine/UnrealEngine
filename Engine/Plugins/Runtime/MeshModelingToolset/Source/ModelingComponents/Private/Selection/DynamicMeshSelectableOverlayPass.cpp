// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableOverlayPass.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Math/TranslationMatrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector4.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PipelineStateCache.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphEvent.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectableOverlayPassLocals
{

static constexpr float UnselectedPointSizePixels = 8.0f;
static constexpr float SelectedPointSizePixels = 8.0f;
static constexpr float LineWidthPixels = 1.5f;

static TAutoConsoleVariable<float> CVarLineWidthMultiplier(
	TEXT("modeling.Selection.VisualizerV2.LineWidthMultiplier"), 1.0f,
	TEXT("Scales selection overlay line widths, including wireframe. Nonpositive values hide lines."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarPointSizeMultiplier(
	TEXT("modeling.Selection.VisualizerV2.PointSizeMultiplier"), 1.0f,
	TEXT("Scales selection overlay point sizes. Nonpositive values hide points."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarOcclusionSlopeWeight(
	TEXT("modeling.Selection.VisualizerV2.OcclusionSlopeWeight"), 2.0f,
	TEXT("Scales the local scene-depth gradient used to tolerate subpixel target-depth sampling differences."),
	ECVF_RenderThreadSafe);

BEGIN_SHADER_PARAMETER_STRUCT(FPointOverlayPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectablePointOverlayVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectablePointOverlayPS::FParameters, PS)

	RDG_BUFFER_ACCESS(VertexPositionPerPoint, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FLineOverlayPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableLineOverlayVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableLineOverlayPS::FParameters, PS)

	RDG_BUFFER_ACCESS(VertexPositionPairPerLine, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FTriangleOverlayPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableTriangleOverlayVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableTriangleOverlayPS::FParameters, PS)

	RDG_BUFFER_ACCESS(VertexPositionsPerTriangleCorner, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

static bool TryMakeCommonParameters(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	bool bUseSelection,
	FDynamicMeshSelectableOverlayCommonParameters& OutCommon)
{
	if (bUseSelection && (Inputs.SelectionMask.IsValid() == false || Inputs.HoverMask.IsValid() == false))
	{
		return false;
	}

	check(Inputs.VisibilityBuffer.IsValid());
	check(Inputs.SceneDepth != nullptr);

	const FDynamicMeshSelectionPixelSpace& PixelSpace = Inputs.VisibilityBuffer.PixelSpace;

	const FMatrix LocalToWorld = Inputs.LocalToWorld.ToMatrixWithScale();
	const FMatrix LocalToTranslatedWorld =
		LocalToWorld * FTranslationMatrix(View.ViewMatrices.GetPreViewTranslation());
	OutCommon.LocalToClip = FMatrix44f(LocalToTranslatedWorld * View.ViewMatrices.GetTranslatedWorldToClip());

	const FIntPoint UnscaledViewRectSize = PixelSpace.UnscaledViewRect.Size();
	const FIntPoint ViewSize = PixelSpace.ViewRect.Size();
	const FVector2D ProjectionJitter = View.ViewMatrices.GetTemporalAAJitter();

	OutCommon.UnscaledViewSize = FVector2f((float)UnscaledViewRectSize.X, (float)UnscaledViewRectSize.Y);
	OutCommon.ViewSize = FVector2f((float)ViewSize.X, (float)ViewSize.Y);
	OutCommon.ViewRectMin = PixelSpace.ViewRect.Min;
	OutCommon.SceneDepthJitterPixels = FVector2f(
		(float)(ProjectionJitter.X * ViewSize.X * 0.5),
		(float)(ProjectionJitter.Y * ViewSize.Y * -0.5));

	OutCommon.UnselectedColor = FVector4f(Inputs.Style.Unselected);
	OutCommon.SelectedColor = FVector4f(Inputs.Style.Selected);
	OutCommon.HoverOverSelectedColor = FVector4f(Inputs.Style.HoverOverSelected);
	OutCommon.HoverOverUnselectedColor = FVector4f(Inputs.Style.HoverOverUnselected);

	const bool bHalfPrecisionSceneDepth = Inputs.SceneDepth->Desc.Format == PF_R16F;
	OutCommon.SceneDeviceDepthMinimumTolerance = bHalfPrecisionSceneDepth ? 1.0e-3f : 2.0e-7f;
	OutCommon.SceneDeviceDepthRelativeTolerance = View.IsPerspectiveProjection()
		? (bHalfPrecisionSceneDepth ? 1.0f / 1024.0f : 1.0e-5f)
		: 0.0f;
	OutCommon.OcclusionSlopeWeight = FMath::Max(0.0f, CVarOcclusionSlopeWeight.GetValueOnRenderThread());

	if (bUseSelection)
	{
		OutCommon.NumSelectableWords = (uint32)Inputs.SelectionMask->NumWords();
		OutCommon.SelectionMask = GraphBuilder.CreateSRV(Inputs.SelectionMask->Register_RenderThread(GraphBuilder));
		OutCommon.HoverMask = GraphBuilder.CreateSRV(Inputs.HoverMask->Register_RenderThread(GraphBuilder));
	}
	else
	{
		OutCommon.NumSelectableWords = 0u;
		OutCommon.SelectionMask = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(uint32)));
		OutCommon.HoverMask = OutCommon.SelectionMask;
	}

	OutCommon.VisibilityTriangleIndex = Inputs.VisibilityBuffer.TriangleIndex;
	OutCommon.VisibilityDepth = Inputs.VisibilityBuffer.Depth;
	OutCommon.VisibilityDepthGradient = Inputs.VisibilityBuffer.DepthGradient;
	OutCommon.SceneDepth = Inputs.SceneDepth;

	return true;
}

static FDepthStencilBinding CreateOverlayDepthBinding(FRDGBuilder& GraphBuilder, const FIntPoint& OverlaySize)
{
	FRDGTextureRef OverlayDepth = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			OverlaySize, PF_DepthStencil, FClearValueBinding::DepthFar, TexCreate_DepthStencilTargetable),
		TEXT("DynamicMeshSelection.OverlayDepth"));
	return FDepthStencilBinding(
		OverlayDepth, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::ENoAction,
		FExclusiveDepthStencil::DepthWrite_StencilNop);
}

static void SetOverlayViewport(FRHICommandList& RHICmdList, const FIntPoint& OverlaySize)
{
	RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)OverlaySize.X, (float)OverlaySize.Y, 1.0f);
}

}

using namespace DynamicMeshSelectableOverlayPassLocals;

float GetDynamicMeshSelectableMaxPointSizePixels()
{
	check(IsInRenderingThread());

	const float SizeMultiplier = FMath::Max(0.0f, CVarPointSizeMultiplier.GetValueOnRenderThread());
	return FMath::Max(UnselectedPointSizePixels, SelectedPointSizePixels) * SizeMultiplier;
}

void AddDynamicMeshSelectablePointOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef VertexPositionPerPoint,
	FRDGBufferRef SelectableVertexPerPoint)
{
	check(IsInRenderingThread());
	check(OverlayLayer != nullptr);
	check(VertexPositionPerPoint != nullptr);
	check(SelectableVertexPerPoint != nullptr);
	check(Inputs.VisibleSelectableMask != nullptr);

	const uint32 NumPoints = SelectableVertexPerPoint->Desc.NumElements;
	check(VertexPositionPerPoint->GetSize()
		== NumPoints * sizeof(FVector3f) * FDynamicMeshSelectablePointOverlayVS::NumVerticesPerPoint);

	const float SizeMultiplier = FMath::Max(0.0f, CVarPointSizeMultiplier.GetValueOnRenderThread());
	if (SizeMultiplier <= 0.0f)
	{
		return;
	}

	FDynamicMeshSelectableOverlayCommonParameters Common;
	if (TryMakeCommonParameters(GraphBuilder, View, Inputs, true, Common) == false)
	{
		return;
	}

	const float MaxPointSizePixels = GetDynamicMeshSelectableMaxPointSizePixels();

	FPointOverlayPassParameters* PassParameters = GraphBuilder.AllocParameters<FPointOverlayPassParameters>();
	PassParameters->VS.Common = Common;
	PassParameters->VS.MaxPointSizePixels = MaxPointSizePixels;
	PassParameters->VS.SelectableVertexPerPoint = GraphBuilder.CreateSRV(SelectableVertexPerPoint, PF_R32_UINT);

	PassParameters->PS.Common = Common;
	PassParameters->PS.MaxPointSizePixels = MaxPointSizePixels;
	PassParameters->PS.UnselectedPointSizePixels = UnselectedPointSizePixels * SizeMultiplier;
	PassParameters->PS.SelectedPointSizePixels = SelectedPointSizePixels * SizeMultiplier;
	PassParameters->PS.VisibleSelectableMask = GraphBuilder.CreateSRV(Inputs.VisibleSelectableMask);

	PassParameters->VertexPositionPerPoint = VertexPositionPerPoint;

	const FIntPoint OverlaySize = Inputs.VisibilityBuffer.PixelSpace.ViewRect.Size();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(OverlayLayer, ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets.DepthStencil = CreateOverlayDepthBinding(GraphBuilder, OverlaySize);

	TShaderMapRef<FDynamicMeshSelectablePointOverlayVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()));
	TShaderMapRef<FDynamicMeshSelectablePointOverlayPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()));

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.DrawOverlayPoints"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, OverlaySize, VertexPositionPerPoint, NumPoints](FRHICommandList& RHICmdList)
		{
			SetOverlayViewport(RHICmdList, OverlaySize);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = TStaticBlendState<>::GetRHI();
			PSOInit.DepthStencilState = TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleStrip;
			PSOInit.BoundShaderState.VertexDeclarationRHI =
				GetDynamicMeshSelectableOverlayVertexDeclaration(FDynamicMeshSelectablePointOverlayVS::NumVerticesPerPoint);
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(RHICmdList, PSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.SetStreamSource(0, VertexPositionPerPoint->GetRHI(), 0);
			RHICmdList.DrawPrimitive(0, FDynamicMeshSelectablePointOverlayVS::NumTrianglesPerQuad, NumPoints);
		});
}

void AddDynamicMeshSelectableLineOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef VertexPositionPairPerLine,
	FRDGBufferRef VertexIDPairPerLine,
	FRDGBufferRef SelectablesPerLine,
	uint32 NumSelectablesPerLine,
	EDynamicMeshSelectableLineSelectionRule SelectionRule)
{
	check(IsInRenderingThread());
	check(OverlayLayer != nullptr);
	check(VertexPositionPairPerLine != nullptr);
	check(VertexIDPairPerLine != nullptr);
	check(NumSelectablesPerLine <= FDynamicMeshSelectableLineOverlayVS::MaxSelectablesPerLine);

	const bool bUseSelection = NumSelectablesPerLine > 0;
	check(bUseSelection == false || SelectablesPerLine != nullptr);

	const uint32 NumLines = VertexIDPairPerLine->Desc.NumElements / FDynamicMeshSelectableLineOverlayVS::NumVerticesPerLine;
	check(VertexIDPairPerLine->Desc.NumElements == NumLines * FDynamicMeshSelectableLineOverlayVS::NumVerticesPerLine);
	check(VertexPositionPairPerLine->GetSize()
		== NumLines * sizeof(FVector3f) * FDynamicMeshSelectableLineOverlayVS::NumVerticesPerLine);
	check(bUseSelection == false || SelectablesPerLine->Desc.NumElements == NumLines * NumSelectablesPerLine);

	const float SizeMultiplier = FMath::Max(0.0f, CVarLineWidthMultiplier.GetValueOnRenderThread());
	if (SizeMultiplier <= 0.0f)
	{
		return;
	}

	FDynamicMeshSelectableOverlayCommonParameters Common;
	if (TryMakeCommonParameters(GraphBuilder, View, Inputs, bUseSelection, Common) == false)
	{
		return;
	}

	FLineOverlayPassParameters* PassParameters = GraphBuilder.AllocParameters<FLineOverlayPassParameters>();
	PassParameters->VS.Common = Common;
	PassParameters->VS.LineWidthPixels = LineWidthPixels * SizeMultiplier;
	PassParameters->VS.bDrawSelected = 0u;
	PassParameters->VS.NumSelectablesPerLine = NumSelectablesPerLine;
	PassParameters->VS.bRequireAllSelectablesPerLine =
		SelectionRule == EDynamicMeshSelectableLineSelectionRule::AllSelectables ? 1u : 0u;
	PassParameters->VS.SelectablesPerLine = GraphBuilder.CreateSRV(
		bUseSelection ? SelectablesPerLine : GSystemTextures.GetDefaultBuffer(GraphBuilder, sizeof(uint32)), PF_R32_UINT);
	PassParameters->VS.VertexIDPairPerLine = GraphBuilder.CreateSRV(VertexIDPairPerLine, PF_R32_UINT);

	if (Inputs.SoftWeights.IsValid())
	{
		PassParameters->VS.MaxVertexID = (uint32)Inputs.SoftWeights->GetMaxVertexID();
		PassParameters->VS.SoftWeightPerVertexID = GraphBuilder.CreateSRV(Inputs.SoftWeights->Register_RenderThread(GraphBuilder));
	}
	else
	{
		PassParameters->VS.MaxVertexID = 0u;
		PassParameters->VS.SoftWeightPerVertexID =
			GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(float)));
	}

	PassParameters->PS.Common = Common;
	PassParameters->PS.Occlusion = GetDynamicMeshSelectableOcclusionParameters(GraphBuilder, Inputs.VisibilityBuffer);
	PassParameters->PS.LineWidthPixels = PassParameters->VS.LineWidthPixels;
	PassParameters->PS.SoftSelectedColor = FVector4f(Inputs.Style.SoftSelected);

	PassParameters->VertexPositionPairPerLine = VertexPositionPairPerLine;

	const FIntPoint OverlaySize = Inputs.VisibilityBuffer.PixelSpace.ViewRect.Size();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(OverlayLayer, ERenderTargetLoadAction::ELoad);

	TShaderMapRef<FDynamicMeshSelectableLineOverlayVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()));
	TShaderMapRef<FDynamicMeshSelectableLineOverlayPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()));

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.DrawOverlayLines"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, OverlaySize, VertexPositionPairPerLine, NumLines, bUseSelection](FRHICommandList& RHICmdList)
		{
			SetOverlayViewport(RHICmdList, OverlaySize);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
				BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
			PSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleStrip;
			PSOInit.BoundShaderState.VertexDeclarationRHI =
				GetDynamicMeshSelectableOverlayVertexDeclaration(FDynamicMeshSelectableLineOverlayVS::NumVerticesPerLine);
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(RHICmdList, PSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.SetStreamSource(0, VertexPositionPairPerLine->GetRHI(), 0);
			RHICmdList.DrawPrimitive(0, FDynamicMeshSelectableLineOverlayVS::NumTrianglesPerQuad, NumLines);

			if (bUseSelection)
			{
				FDynamicMeshSelectableLineOverlayVS::FParameters SelectedVertexParameters = PassParameters->VS;
				SelectedVertexParameters.bDrawSelected = 1u;
				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), SelectedVertexParameters);
				RHICmdList.DrawPrimitive(0, FDynamicMeshSelectableLineOverlayVS::NumTrianglesPerQuad, NumLines);
			}
		});
}

void AddDynamicMeshSelectableTriangleOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef VertexPositionsPerTriangleCorner,
	FRDGBufferRef SelectableFacePerTriangle)
{
	check(IsInRenderingThread());
	check(OverlayLayer != nullptr);
	check(VertexPositionsPerTriangleCorner != nullptr);
	check(SelectableFacePerTriangle != nullptr);

	const uint32 NumTriangles = SelectableFacePerTriangle->Desc.NumElements;
	check(VertexPositionsPerTriangleCorner->GetSize()
		== NumTriangles * sizeof(FVector3f) * FDynamicMeshSelectableTriangleOverlayVS::NumVerticesPerTriangle);

	FDynamicMeshSelectableOverlayCommonParameters Common;
	if (TryMakeCommonParameters(GraphBuilder, View, Inputs, true, Common) == false)
	{
		return;
	}

	FTriangleOverlayPassParameters* PassParameters = GraphBuilder.AllocParameters<FTriangleOverlayPassParameters>();
	PassParameters->VS.Common = Common;
	PassParameters->VS.SelectableFacePerTriangle = GraphBuilder.CreateSRV(SelectableFacePerTriangle, PF_R32_UINT);

	PassParameters->PS.Common = Common;

	PassParameters->VertexPositionsPerTriangleCorner = VertexPositionsPerTriangleCorner;

	const FIntPoint OverlaySize = Inputs.VisibilityBuffer.PixelSpace.ViewRect.Size();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(OverlayLayer, ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets.DepthStencil = CreateOverlayDepthBinding(GraphBuilder, OverlaySize);

	TShaderMapRef<FDynamicMeshSelectableTriangleOverlayVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()));
	TShaderMapRef<FDynamicMeshSelectableTriangleOverlayPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()));

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.DrawOverlayTriangles"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, OverlaySize, VertexPositionsPerTriangleCorner, NumTriangles](FRHICommandList& RHICmdList)
		{
			SetOverlayViewport(RHICmdList, OverlaySize);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = TStaticBlendState<>::GetRHI();
			PSOInit.DepthStencilState = TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleList;
			PSOInit.BoundShaderState.VertexDeclarationRHI =
				GetDynamicMeshSelectableOverlayVertexDeclaration(FDynamicMeshSelectableTriangleOverlayVS::NumVerticesPerTriangle);
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(RHICmdList, PSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.SetStreamSource(0, VertexPositionsPerTriangleCorner->GetRHI(), 0);
			RHICmdList.DrawPrimitive(0, FDynamicMeshSelectableTriangleOverlayVS::NumTrianglesPerTriangle, NumTriangles);
		});
}

}
