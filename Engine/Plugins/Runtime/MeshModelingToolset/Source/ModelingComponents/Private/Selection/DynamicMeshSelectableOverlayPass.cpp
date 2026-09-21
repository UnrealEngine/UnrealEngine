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

BEGIN_SHADER_PARAMETER_STRUCT(FOverlayPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableOverlayVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableOverlayPS::FParameters, PS)

	RDG_BUFFER_ACCESS(RenderablePositions, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

static void AddSelectableOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGEventName EventName,
	EDynamicMeshSelectableRenderableType RenderableType,
	bool bUseSelection,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable)
{
	check(IsInRenderingThread());
	check(RenderablePositions != nullptr);
	check(SelectablePerRenderable != nullptr);

	const uint32 NumVerticesPerRenderable = GetDynamicMeshSelectableOverlayNumVerticesPerRenderable(RenderableType);
	const uint32 NumInstances = SelectablePerRenderable->Desc.NumElements;
	check(RenderablePositions->GetSize() == NumInstances * sizeof(FVector3f) * NumVerticesPerRenderable);

	float SizeMultiplier = 1.0f;
	if (RenderableType == EDynamicMeshSelectableRenderableType::Point)
	{
		SizeMultiplier = FMath::Max(0.0f, CVarPointSizeMultiplier.GetValueOnRenderThread());
	}
	else if (RenderableType == EDynamicMeshSelectableRenderableType::Line)
	{
		SizeMultiplier = FMath::Max(0.0f, CVarLineWidthMultiplier.GetValueOnRenderThread());
	}

	if (SizeMultiplier <= 0.0f)
	{
		return;
	}

	if (bUseSelection && (Inputs.SelectionMask.IsValid() == false || Inputs.HoverMask.IsValid() == false))
	{
		return;
	}

	check(Inputs.VisibilityBuffer.IsValid());

	const FDynamicMeshSelectionPixelSpace& PixelSpace = Inputs.VisibilityBuffer.PixelSpace;

	const FMatrix LocalToWorld = Inputs.LocalToWorld.ToMatrixWithScale();
	const FMatrix LocalToTranslatedWorld =
		LocalToWorld * FTranslationMatrix(View.ViewMatrices.GetPreViewTranslation());
	const FMatrix44f LocalToClip =
		FMatrix44f(LocalToTranslatedWorld * View.ViewMatrices.GetTranslatedWorldToClip());

	const FIntPoint UnscaledViewRectSize = PixelSpace.UnscaledViewRect.Size();

	FOverlayPassParameters* PassParameters = GraphBuilder.AllocParameters<FOverlayPassParameters>();
	PassParameters->VS.LocalToClip = LocalToClip;

	PassParameters->VS.UnscaledViewSize = FVector2f((float)UnscaledViewRectSize.X, (float)UnscaledViewRectSize.Y);

	PassParameters->PS.UnscaledViewSize = PassParameters->VS.UnscaledViewSize;

	PassParameters->PS.NumSelectableWords = bUseSelection ? (uint32)Inputs.SelectionMask->NumWords() : 0u;
	PassParameters->PS.UnselectedColor = FVector4f(Inputs.Style.Unselected);
	PassParameters->PS.SelectedColor = FVector4f(Inputs.Style.Selected);
	PassParameters->PS.HoverOverSelectedColor = FVector4f(Inputs.Style.HoverOverSelected);
	PassParameters->PS.HoverOverUnselectedColor = FVector4f(Inputs.Style.HoverOverUnselected);

	const FIntPoint ViewSize = PixelSpace.ViewRect.Size();
	const FVector2D ProjectionJitter = View.ViewMatrices.GetTemporalAAJitter();

	PassParameters->PS.ViewRectMin = PixelSpace.ViewRect.Min;
	PassParameters->PS.ViewSize = FVector2f((float)ViewSize.X, (float)ViewSize.Y);
	PassParameters->VS.ViewSize = PassParameters->PS.ViewSize;
	PassParameters->PS.SceneDepthJitterPixels = FVector2f(
		(float)(ProjectionJitter.X * ViewSize.X * 0.5),
		(float)(ProjectionJitter.Y * ViewSize.Y * -0.5));

	const bool bHalfPrecisionSceneDepth = Inputs.SceneDepth->Desc.Format == PF_R16F;
	PassParameters->PS.SceneDeviceDepthMinimumTolerance = bHalfPrecisionSceneDepth ? 1.0e-3f : 2.0e-7f;
	PassParameters->PS.SceneDeviceDepthRelativeTolerance = View.IsPerspectiveProjection()
		? (bHalfPrecisionSceneDepth ? 1.0f / 1024.0f : 1.0e-5f)
		: 0.0f;
	PassParameters->PS.OcclusionSlopeWeight = FMath::Max(0.0f, CVarOcclusionSlopeWeight.GetValueOnRenderThread());

	PassParameters->PS.VisibilityTriangleIndex = Inputs.VisibilityBuffer.TriangleIndex;
	PassParameters->PS.VisibilityDepth = Inputs.VisibilityBuffer.Depth;
	PassParameters->PS.VisibilityDepthGradient = Inputs.VisibilityBuffer.DepthGradient;
	PassParameters->PS.SceneDepth = Inputs.SceneDepth;
	PassParameters->RenderablePositions = RenderablePositions;
	PassParameters->VS.SelectablePerRenderable = GraphBuilder.CreateSRV(SelectablePerRenderable, PF_R32_UINT);

	if (RenderableType == EDynamicMeshSelectableRenderableType::Point)
	{
		const float MaxPointSizePixels = GetDynamicMeshSelectableMaxPointSizePixels();
		PassParameters->VS.MaxPointSizePixels = MaxPointSizePixels;
		PassParameters->PS.MaxPointSizePixels = MaxPointSizePixels;
		PassParameters->PS.UnselectedPointSizePixels = UnselectedPointSizePixels * SizeMultiplier;
		PassParameters->PS.SelectedPointSizePixels = SelectedPointSizePixels * SizeMultiplier;
		PassParameters->PS.VisibleSelectableMask = GraphBuilder.CreateSRV(Inputs.VisibleSelectableMask);
	}
	else if (RenderableType == EDynamicMeshSelectableRenderableType::Line)
	{
		PassParameters->VS.LineWidthPixels = LineWidthPixels * SizeMultiplier;
		PassParameters->PS.LineWidthPixels = PassParameters->VS.LineWidthPixels;
		PassParameters->PS.Occlusion = GetDynamicMeshSelectableOcclusionParameters(GraphBuilder, Inputs.VisibilityBuffer);
	}

	if (bUseSelection)
	{
		PassParameters->PS.SelectionMask = GraphBuilder.CreateSRV(Inputs.SelectionMask->Register_RenderThread(GraphBuilder));
		PassParameters->PS.HoverMask = GraphBuilder.CreateSRV(Inputs.HoverMask->Register_RenderThread(GraphBuilder));
	}
	else
	{
		const uint32 EmptyMaskWord = 0;
		FRDGBufferRef EmptyMask = CreateStructuredBuffer(
			GraphBuilder, TEXT("DynamicMeshSelection.EmptyMask"), sizeof(uint32), 1, &EmptyMaskWord, sizeof(uint32));
		PassParameters->PS.SelectionMask = GraphBuilder.CreateSRV(EmptyMask);
		PassParameters->PS.HoverMask = PassParameters->PS.SelectionMask;
	}

	PassParameters->VS.NumSelectableWords = PassParameters->PS.NumSelectableWords;
	PassParameters->VS.bDrawSelected = 0u;
	PassParameters->VS.SelectionMask = PassParameters->PS.SelectionMask;
	PassParameters->VS.HoverMask = PassParameters->PS.HoverMask;

	check(OverlayLayer != nullptr);
	PassParameters->RenderTargets[0] = FRenderTargetBinding(
		OverlayLayer, ERenderTargetLoadAction::ELoad);

	const bool bUseOverlayDepth = RenderableType != EDynamicMeshSelectableRenderableType::Line;
	if (bUseOverlayDepth)
	{
		FRDGTextureRef OverlayDepth = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(
				PixelSpace.ViewRect.Size(), PF_DepthStencil, FClearValueBinding::DepthFar,
				TexCreate_DepthStencilTargetable),
			TEXT("DynamicMeshSelection.OverlayDepth"));
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
			OverlayDepth, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::ENoAction,
			FExclusiveDepthStencil::DepthWrite_StencilNop);
	}

	FDynamicMeshSelectableOverlayVS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FDynamicMeshSelectableRenderableType>(RenderableType);
	TShaderMapRef<FDynamicMeshSelectableOverlayVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);
	TShaderMapRef<FDynamicMeshSelectableOverlayPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);

	const FIntPoint OverlaySize = PixelSpace.ViewRect.Size();

	GraphBuilder.AddPass(
		MoveTemp(EventName),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, OverlaySize, RenderableType,
			RenderablePositions, NumInstances, bUseSelection, bUseOverlayDepth](FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)OverlaySize.X, (float)OverlaySize.Y, 1.0f);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);

			PSOInit.BlendState = bUseOverlayDepth
				? TStaticBlendState<>::GetRHI()
				: TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
					BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
			PSOInit.DepthStencilState = bUseOverlayDepth
				? TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI()
				: TStaticDepthStencilState<false, CF_Always>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();

			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			const uint32 NumTrianglesPerRenderable = GetDynamicMeshSelectableOverlayNumTrianglesPerRenderable(RenderableType);
			PSOInit.PrimitiveType = RenderableType == EDynamicMeshSelectableRenderableType::Face ? PT_TriangleList : PT_TriangleStrip;
			PSOInit.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectableOverlayVertexDeclaration(RenderableType);

			SetGraphicsPipelineState(RHICmdList, PSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.SetStreamSource(0, RenderablePositions->GetRHI(), 0);
			RHICmdList.DrawPrimitive(0, NumTrianglesPerRenderable, NumInstances);

			if (RenderableType == EDynamicMeshSelectableRenderableType::Line && bUseSelection)
			{
				FDynamicMeshSelectableOverlayVS::FParameters VertexParameters = PassParameters->VS;
				VertexParameters.bDrawSelected = 1u;
				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), VertexParameters);
				RHICmdList.DrawPrimitive(0, NumTrianglesPerRenderable, NumInstances);
			}
		});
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
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable)
{
	AddSelectableOverlayPass(
		GraphBuilder, View, Inputs, OverlayLayer, RDG_EVENT_NAME("DynamicMeshSelection.DrawOverlayPoints"),
		EDynamicMeshSelectableRenderableType::Point, true, RenderablePositions, SelectablePerRenderable);
}

void AddDynamicMeshSelectableLineOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable,
	bool bUseSelection)
{
	AddSelectableOverlayPass(
		GraphBuilder, View, Inputs, OverlayLayer, RDG_EVENT_NAME("DynamicMeshSelection.DrawOverlayLines"),
		EDynamicMeshSelectableRenderableType::Line, bUseSelection, RenderablePositions, SelectablePerRenderable);
}

void AddDynamicMeshSelectableFaceOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable)
{
	AddSelectableOverlayPass(
		GraphBuilder, View, Inputs, OverlayLayer, RDG_EVENT_NAME("DynamicMeshSelection.DrawOverlayFaces"),
		EDynamicMeshSelectableRenderableType::Face, true, RenderablePositions, SelectablePerRenderable);
}

}
