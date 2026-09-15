// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableOverlayPass.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Math/TranslationMatrix.h"
#include "Math/UnrealMathUtility.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PipelineStateCache.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectableOverlayPassLocals
{

static constexpr float UnselectedPointSizePixels = 8.0f;
static constexpr float SelectedPointSizePixels = 8.0f;
static constexpr float FeatherPixels = 1.0f;

static TAutoConsoleVariable<float> CVarOcclusionSlopeWeight(
	TEXT("modeling.Selection.VisualizerV2.OcclusionSlopeWeight"), 2.0f,
	TEXT("Scales the local scene-depth gradient used to tolerate subpixel target-depth sampling differences."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarDebugMode(
	TEXT("modeling.Selection.VisualizerV2.DebugMode"), 0,
	TEXT("Selection overlay diagnostic view.\n")
	TEXT("0: Normal rendering\n")
	TEXT("1: Target self-visibility (green visible, red hidden)\n")
	TEXT("2: Fragment base alpha (white opaque, black transparent)\n")
	TEXT("3: Scene occlusion (red occluded, green visible)\n")
	TEXT("4: Target surface depth (green), point-center depth fallback (blue)"),
	ECVF_RenderThreadSafe);

BEGIN_SHADER_PARAMETER_STRUCT(FOverlayPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableOverlayVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableOverlayPS::FParameters, PS)

	RDG_BUFFER_ACCESS(RenderablePositions, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

static FVector4f ToVector4f(const FLinearColor& Color)
{
	return FVector4f(Color.R, Color.G, Color.B, Color.A);
}

}

using namespace DynamicMeshSelectableOverlayPassLocals;

void AddDynamicMeshSelectablePointOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable)
{
	check(IsInRenderingThread());

	if (Inputs.SelectionMask.IsValid() == false || Inputs.HoverMask.IsValid() == false)
	{
		return;
	}

	check(RenderablePositions != nullptr);
	check(SelectablePerRenderable != nullptr);
	check(RenderablePositions->GetSize() == SelectablePerRenderable->Desc.NumElements * sizeof(FVector3f));

	const FDynamicMeshSelectionPixelSpace& PixelSpace = Inputs.VisibilityBuffer.PixelSpace;

	const EDynamicMeshSelectableRenderableType RenderableType = EDynamicMeshSelectableRenderableType::Point;

	const FMatrix LocalToWorld = Inputs.LocalToWorld.ToMatrixWithScale();
	const FMatrix LocalToTranslatedWorld =
		LocalToWorld * FTranslationMatrix(View.ViewMatrices.GetPreViewTranslation());
	const FMatrix44f LocalToClip =
		FMatrix44f(LocalToTranslatedWorld * View.ViewMatrices.GetTranslatedWorldToClip());

	const float MaxPointSizePixels = FMath::Max(UnselectedPointSizePixels, SelectedPointSizePixels);
	const FIntPoint UnscaledViewRectSize = PixelSpace.UnscaledViewRect.Size();

	FOverlayPassParameters* PassParameters = GraphBuilder.AllocParameters<FOverlayPassParameters>();
	PassParameters->VS.LocalToClip = LocalToClip;

	PassParameters->VS.UnscaledViewSize = FVector2f((float)UnscaledViewRectSize.X, (float)UnscaledViewRectSize.Y);
	PassParameters->VS.MaxPointSizePixels = MaxPointSizePixels;
	PassParameters->VS.FeatherPixels = FeatherPixels;

	PassParameters->PS.MaxPointSizePixels = MaxPointSizePixels;
	PassParameters->PS.UnselectedPointSizePixels = UnselectedPointSizePixels;
	PassParameters->PS.SelectedPointSizePixels = SelectedPointSizePixels;
	PassParameters->PS.FeatherPixels = FeatherPixels;

	PassParameters->PS.UnselectedColor = ToVector4f(Inputs.Style.Unselected);
	PassParameters->PS.SelectedColor = ToVector4f(Inputs.Style.Selected);
	PassParameters->PS.HoverOverSelectedColor = ToVector4f(Inputs.Style.HoverOverSelected);
	PassParameters->PS.HoverOverUnselectedColor = ToVector4f(Inputs.Style.HoverOverUnselected);

	PassParameters->PS.NumSelectableWords = (uint32)Inputs.SelectionMask->NumWords();
	PassParameters->PS.DebugMode = (uint32)FMath::Clamp(CVarDebugMode.GetValueOnRenderThread(), 0, 4);

	const FIntPoint ViewSize = PixelSpace.ViewRect.Size();
	const FVector2D ProjectionJitter = View.ViewMatrices.GetTemporalAAJitter();

	PassParameters->PS.ViewRectMin = PixelSpace.ViewRect.Min;
	PassParameters->PS.ViewSize = FVector2f((float)ViewSize.X, (float)ViewSize.Y);
	PassParameters->PS.SceneDepthJitterPixels = FVector2f(
		(float)(ProjectionJitter.X * ViewSize.X * 0.5),
		(float)(ProjectionJitter.Y * ViewSize.Y * -0.5));

	PassParameters->PS.SceneDeviceDepthRelativeTolerance = Inputs.SceneDepth->Desc.Format == PF_R16F ? 1.0f / 1024.0f : 1.0e-5f;
	PassParameters->PS.OcclusionSlopeWeight = FMath::Max(0.0f, CVarOcclusionSlopeWeight.GetValueOnRenderThread());

	PassParameters->PS.VisibilityTriangleIndex = Inputs.VisibilityBuffer.TriangleIndex;
	PassParameters->PS.VisibilityDepth = Inputs.VisibilityBuffer.Depth;
	PassParameters->PS.SceneDepth = Inputs.SceneDepth;

	PassParameters->PS.VisibleSelectableMask = GraphBuilder.CreateSRV(Inputs.VisibleSelectableMask);
	PassParameters->PS.SelectablePerRenderable = GraphBuilder.CreateSRV(SelectablePerRenderable, PF_R32_UINT);

	PassParameters->PS.SelectionMask = GraphBuilder.CreateSRV(Inputs.SelectionMask->Register_RenderThread(GraphBuilder));
	PassParameters->PS.HoverMask = GraphBuilder.CreateSRV(Inputs.HoverMask->Register_RenderThread(GraphBuilder));

	PassParameters->RenderablePositions = RenderablePositions;

	PassParameters->RenderTargets[0] = FRenderTargetBinding(Inputs.OverlayColor, ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		Inputs.OverlayDepth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction,
		FExclusiveDepthStencil::DepthWrite_StencilNop);

	FDynamicMeshSelectableOverlayVS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FDynamicMeshSelectableRenderableType>(RenderableType);
	TShaderMapRef<FDynamicMeshSelectableOverlayVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);
	TShaderMapRef<FDynamicMeshSelectableOverlayPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);

	const uint32 NumInstances = SelectablePerRenderable->Desc.NumElements;
	const FIntPoint OverlaySize = PixelSpace.ViewRect.Size();

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.DrawOverlayPoints"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, RenderablePositions, NumInstances,
			OverlaySize, RenderableType](FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)OverlaySize.X, (float)OverlaySize.Y, 1.0f);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);

			PSOInit.PrimitiveType = PT_TriangleStrip;
			PSOInit.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
				BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.DepthStencilState = TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI();

			PSOInit.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectableOverlayVertexDeclaration(RenderableType);
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			SetGraphicsPipelineState(RHICmdList, PSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.SetStreamSource(0, RenderablePositions->GetRHI(), 0);
			RHICmdList.DrawPrimitive(0, 2u, NumInstances);
		});
}

}
