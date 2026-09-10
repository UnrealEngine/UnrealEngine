// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionSceneViewExtension.h"

#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "Math/TranslationMatrix.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PipelineStateCache.h"
#include "PixelShaderUtils.h"
#include "PostProcess/MobilePostProcessInputs.h"
#include "PostProcess/PostProcessInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectionSceneViewExtensionLocals
{

static constexpr float UnselectedPointSizePixels = 8.0f;
static constexpr float SelectedPointSizePixels = 10.0f;
static constexpr float FeatherPixels = 1.0f;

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

static FRDGBufferRef RegisterEyeAdaptation(FRDGBuilder& GraphBuilder, const FSceneView& View)
{
	if (View.HasValidEyeAdaptationBuffer())
	{
		return GraphBuilder.RegisterExternalBuffer(
			View.GetEyeAdaptationBuffer(), ERDGBufferFlags::MultiFrame);
	}

	const FVector4f DefaultExposure = FVector4f::One();
	return CreateStructuredBuffer(
		GraphBuilder, TEXT("DynamicMeshSelection.DefaultEyeAdaptation"),
		sizeof(FVector4f), 1, &DefaultExposure, sizeof(FVector4f));
}

} // namespace DynamicMeshSelectionSceneViewExtensionLocals

using namespace DynamicMeshSelectionSceneViewExtensionLocals;

FDynamicMeshSelectionSceneViewExtension::FDynamicMeshSelectionSceneViewExtension(
	const FAutoRegister& AutoRegister, UWorld* InWorld)
	: FWorldSceneViewExtension(AutoRegister, InWorld)
{
}

void FDynamicMeshSelectionSceneViewExtension::SetVisible(bool bVisible)
{
	DisplayState.bVisible = bVisible;
	bDisplayDirty = true;
}

void FDynamicMeshSelectionSceneViewExtension::SetStyle(const FGeometrySelectionVisualizerStyle& Style)
{
	DisplayState.Style = Style;
	bDisplayDirty = true;
}

void FDynamicMeshSelectionSceneViewExtension::SetLocalToWorld(const FTransform& LocalToWorld)
{
	DisplayState.LocalToWorld = LocalToWorld;
	bDisplayDirty = true;
}

void FDynamicMeshSelectionSceneViewExtension::SetSelectable(FDynamicMeshSelectableModeRenderDataPtr ModeRenderData)
{
	DisplayState.ModeRenderData = MoveTemp(ModeRenderData);
	DisplayState.SelectionMask.Reset();
	DisplayState.HoverMask.Reset();
	bDisplayDirty = true;
}

void FDynamicMeshSelectionSceneViewExtension::SetSelection(FDynamicMeshSelectableBitMaskGPUPtr Mask)
{
	DisplayState.SelectionMask = MoveTemp(Mask);
	bDisplayDirty = true;
}

void FDynamicMeshSelectionSceneViewExtension::SetHover(FDynamicMeshSelectableBitMaskGPUPtr Mask)
{
	DisplayState.HoverMask = MoveTemp(Mask);
	bDisplayDirty = true;
}

void FDynamicMeshSelectionSceneViewExtension::PostCreateSceneRenderer(
	const FSceneViewFamily& InViewFamily, ISceneRenderer* Renderer)
{
	if (bDisplayDirty == false)
	{
		return;
	}
	bDisplayDirty = false;

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectionSetDisplay)(
		[Extension = SharedThis(this), DisplayState = DisplayState](FRHICommandListImmediate&)
		{
			Extension->DisplayState_RenderThread = DisplayState;
		});
}

void FDynamicMeshSelectionSceneViewExtension::PrePostProcessPass_RenderThread(
	FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs)
{
	if (Inputs.SceneTextures == nullptr)
	{
		return;
	}

	Draw_RenderThread(GraphBuilder, View, Inputs.SceneTextures->GetContents()->SceneColorTexture);
}

void FDynamicMeshSelectionSceneViewExtension::PrePostProcessPassMobile_RenderThread(
	FRDGBuilder& GraphBuilder, const FSceneView& View, const FMobilePostProcessingInputs& Inputs)
{
	if (Inputs.SceneTextures == nullptr)
	{
		return;
	}

	Draw_RenderThread(GraphBuilder, View, Inputs.SceneTextures->GetContents()->SceneColorTexture);
}

void FDynamicMeshSelectionSceneViewExtension::Draw_RenderThread(
	FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef SceneColor)
{
	if (DisplayState_RenderThread.CanDraw() == false || SceneColor == nullptr)
	{
		return;
	}

	FDynamicMeshSelectionPixelSpace PixelSpace;
	PixelSpace.RenderViewRect = UE::FXRenderingUtils::GetRawViewRectUnsafe(View);
	PixelSpace.UnscaledViewRect = View.UnscaledViewRect;
	if (PixelSpace.IsValid() == false)
	{
		return;
	}

	FRDGTextureRef OverlayColor = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			PixelSpace.RenderViewRect.Size(), PF_FloatRGBA, FClearValueBinding::Transparent,
			TexCreate_RenderTargetable | TexCreate_ShaderResource),
		TEXT("DynamicMeshSelection.Color"));

	AddClearRenderTargetPass(
		GraphBuilder, OverlayColor, FLinearColor::Transparent,
		FIntRect(FIntPoint::ZeroValue, PixelSpace.RenderViewRect.Size()));

	DrawRenderables_RenderThread(GraphBuilder, View, PixelSpace, OverlayColor);

	FDynamicMeshSelectableOverlayComposePS::FParameters* ComposeParameters =
		GraphBuilder.AllocParameters<FDynamicMeshSelectableOverlayComposePS::FParameters>();
	ComposeParameters->View = View.ViewUniformBuffer;
	ComposeParameters->OverlayColorTexture = OverlayColor;
	ComposeParameters->EyeAdaptationBuffer = GraphBuilder.CreateSRV(RegisterEyeAdaptation(GraphBuilder, View));
	ComposeParameters->RenderTargets[0] = FRenderTargetBinding(SceneColor, ERenderTargetLoadAction::ELoad);

	TShaderMapRef<FDynamicMeshSelectableOverlayComposePS> ComposePixelShader(
		GetGlobalShaderMap(View.GetShaderPlatform()));

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		GetGlobalShaderMap(View.GetShaderPlatform()),
		RDG_EVENT_NAME("DynamicMeshSelection.Compose"),
		ComposePixelShader,
		ComposeParameters,
		FIntRect(FIntPoint::ZeroValue, SceneColor->Desc.Extent),
		TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
			BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI());
}

void FDynamicMeshSelectionSceneViewExtension::DrawRenderables_RenderThread(
	FRDGBuilder& GraphBuilder, const FSceneView& View, const FDynamicMeshSelectionPixelSpace& PixelSpace,
	FRDGTextureRef OverlayColor)
{
	const FDynamicMeshSelectableModeRenderData& ModeRenderData = *DisplayState_RenderThread.ModeRenderData;
	FRDGBufferRef RenderablePositions = ModeRenderData.RegisterPositionPerRenderableVertex_RenderThread(GraphBuilder);

	const FMatrix LocalToWorld = DisplayState_RenderThread.LocalToWorld.ToMatrixWithScale();
	const FMatrix LocalToTranslatedWorld =
		LocalToWorld * FTranslationMatrix(View.ViewMatrices.GetPreViewTranslation());
	const FMatrix44f LocalToClip =
		FMatrix44f(LocalToTranslatedWorld * View.ViewMatrices.GetTranslatedWorldToClip());

	const float MaxPointSizePixels = FMath::Max(UnselectedPointSizePixels, SelectedPointSizePixels);
	const FIntPoint UnscaledViewRectSize = PixelSpace.UnscaledViewRect.Size();

	FOverlayPassParameters* PassParameters = GraphBuilder.AllocParameters<FOverlayPassParameters>();
	PassParameters->VS.LocalToClip = LocalToClip;
	PassParameters->VS.UnscaledPixelSpaceSize = FVector2f((float)UnscaledViewRectSize.X, (float)UnscaledViewRectSize.Y);
	PassParameters->VS.MaxPointSizePixels = MaxPointSizePixels;
	PassParameters->VS.FeatherPixels = FeatherPixels;

	PassParameters->PS.MaxPointSizePixels = MaxPointSizePixels;
	PassParameters->PS.UnselectedPointSizePixels = UnselectedPointSizePixels;
	PassParameters->PS.SelectedPointSizePixels = SelectedPointSizePixels;
	PassParameters->PS.FeatherPixels = FeatherPixels;
	PassParameters->PS.UnselectedColor = ToVector4f(DisplayState_RenderThread.Style.Unselected);
	PassParameters->PS.SelectedColor = ToVector4f(DisplayState_RenderThread.Style.Selected);
	PassParameters->PS.HoverOverSelectedColor = ToVector4f(DisplayState_RenderThread.Style.HoverOverSelected);
	PassParameters->PS.HoverOverUnselectedColor = ToVector4f(DisplayState_RenderThread.Style.HoverOverUnselected);
	PassParameters->PS.NumSelectableWords = (uint32)DisplayState_RenderThread.SelectionMask->NumWords();
	PassParameters->PS.SelectablePerRenderable = GraphBuilder.CreateSRV(
		ModeRenderData.RegisterSelectablePerRenderable_RenderThread(GraphBuilder), PF_R32_UINT);
	PassParameters->PS.SelectionMask = GraphBuilder.CreateSRV(DisplayState_RenderThread.SelectionMask->Register_RenderThread(GraphBuilder));
	PassParameters->PS.HoverMask = GraphBuilder.CreateSRV(DisplayState_RenderThread.HoverMask->Register_RenderThread(GraphBuilder));

	PassParameters->RenderablePositions = RenderablePositions;
	PassParameters->RenderTargets[0] = FRenderTargetBinding(OverlayColor, ERenderTargetLoadAction::ELoad);

	TShaderMapRef<FDynamicMeshSelectableOverlayVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()));
	TShaderMapRef<FDynamicMeshSelectableOverlayPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()));

	const int32 NumInstances = ModeRenderData.NumRenderables;
	const FIntPoint OverlaySize = PixelSpace.RenderViewRect.Size();

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.DrawRenderables"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, RenderablePositions, NumInstances,
			OverlaySize](FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)OverlaySize.X, (float)OverlaySize.Y, 1.0f);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.PrimitiveType = PT_TriangleStrip;
			PSOInit.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
				BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			PSOInit.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectableOverlayVertexDeclaration();
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(RHICmdList, PSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.SetStreamSource(0, RenderablePositions->GetRHI(), 0);
			RHICmdList.DrawPrimitive(0, 2, NumInstances);
		});
}

} // namespace UE::Geometry
