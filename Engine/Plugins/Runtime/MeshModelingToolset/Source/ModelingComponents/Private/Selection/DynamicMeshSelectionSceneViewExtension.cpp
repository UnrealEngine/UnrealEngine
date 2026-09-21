// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionSceneViewExtension.h"

#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "Math/TranslationMatrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector4.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PixelFormat.h"
#include "PixelShaderUtils.h"
#include "PostProcess/MobilePostProcessInputs.h"
#include "PostProcess/PostProcessInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "Selection/DynamicMeshSelectableOverlayPass.h"
#include "Selection/DynamicMeshSelectableVisibilityPass.h"
#include "Selection/DynamicMeshSelectionPixelSpace.h"
#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"
#include "SystemTextures.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectionSceneViewExtensionLocals
{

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

void FDynamicMeshSelectionSceneViewExtension::SetSelectable(FDynamicMeshSelectableModeData::FRenderDataPtr ModeRenderData)
{
	DisplayState.ModeRenderData = MoveTemp(ModeRenderData);
	DisplayState.SelectionMask.Reset();
	DisplayState.HoverMask.Reset();
	DisplayState.SoftWeights.Reset();
	bDisplayDirty = true;
}

void FDynamicMeshSelectionSceneViewExtension::SetSelection(
	FDynamicMeshSelectableBitMaskGPUPtr Mask, FDynamicMeshSelectableSoftWeightsGPUPtr SoftWeights)
{
	DisplayState.SelectionMask = MoveTemp(Mask);
	DisplayState.SoftWeights = MoveTemp(SoftWeights);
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

	RenderOverlay_RenderThread(
		GraphBuilder, View, Inputs.SceneTextures->GetContents()->SceneColorTexture,
		Inputs.SceneTextures->GetContents()->SceneDepthTexture);
}

void FDynamicMeshSelectionSceneViewExtension::PrePostProcessPassMobile_RenderThread(
	FRDGBuilder& GraphBuilder, const FSceneView& View, const FMobilePostProcessingInputs& Inputs)
{
	if (Inputs.SceneTextures == nullptr)
	{
		return;
	}

	const FMobileSceneTextureUniformParameters& SceneTextures = *Inputs.SceneTextures->GetContents();
	const FRDGSystemTextures& SystemTextures = FRDGSystemTextures::Get(GraphBuilder);
	FRDGTextureRef SceneDepth = SceneTextures.SceneDepthTexture;
	if (SceneDepth == SystemTextures.DepthDummy)
	{
		SceneDepth = SceneTextures.SceneDepthAuxTexture != SystemTextures.Black
			? SceneTextures.SceneDepthAuxTexture
			: nullptr;
	}

	RenderOverlay_RenderThread(GraphBuilder, View, SceneTextures.SceneColorTexture, SceneDepth);
}

void FDynamicMeshSelectionSceneViewExtension::RenderOverlay_RenderThread(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	FRDGTextureRef SceneColor,
	FRDGTextureRef SceneDepth)
{
	if (DisplayState_RenderThread.CanRenderOverlay_RenderThread() == false || SceneColor == nullptr || SceneDepth == nullptr)
	{
		return;
	}

	FDynamicMeshSelectionPixelSpace PixelSpace;
	PixelSpace.ViewRect = UE::FXRenderingUtils::GetRawViewRectUnsafe(View);
	PixelSpace.UnscaledViewRect = View.UnscaledViewRect;
	if (PixelSpace.IsValid() == false)
	{
		return;
	}

	const FMatrix LocalToWorld = DisplayState_RenderThread.LocalToWorld.ToMatrixWithScale();
	const FMatrix LocalToTranslatedWorld =
		LocalToWorld * FTranslationMatrix(View.ViewMatrices.GetPreViewTranslation());
	const FMatrix TranslatedWorldToClipWithoutJitter =
		View.ViewMatrices.GetTranslatedViewMatrix() * View.ViewMatrices.GetViewToClipNoAA();

	FDynamicMeshSelectionTriangleVisibilityInputs VisibilityInputs;
	VisibilityInputs.LocalToWorld = LocalToWorld;
	VisibilityInputs.LocalToClip = FMatrix44f(LocalToTranslatedWorld * TranslatedWorldToClipWithoutJitter);
	VisibilityInputs.LocalViewOrigin =
		FVector3f(LocalToWorld.InverseTransformPosition(View.ViewMatrices.GetViewOrigin()));
	VisibilityInputs.LocalViewDirection =
		FVector3f(LocalToWorld.InverseTransformVector(View.GetViewDirection()).GetSafeNormal());
	VisibilityInputs.bPerspective = View.IsPerspectiveProjection();
	VisibilityInputs.PixelSpace = PixelSpace;

	const FDynamicMeshSelectableModeData::FRenderData& ModeRenderData = *DisplayState_RenderThread.ModeRenderData;

	FDynamicMeshSelectableOverlayInputs OverlayInputs;
	OverlayInputs.SelectionMask = DisplayState_RenderThread.SelectionMask;
	OverlayInputs.HoverMask = DisplayState_RenderThread.HoverMask;
	OverlayInputs.SoftWeights = DisplayState_RenderThread.SoftWeights;
	OverlayInputs.LocalToWorld = DisplayState_RenderThread.LocalToWorld;
	OverlayInputs.Style = DisplayState_RenderThread.Style;

	OverlayInputs.VisibilityBuffer = AddDynamicMeshSelectionTriangleVisibilityPass(
		GraphBuilder, VisibilityInputs, GraphBuilder.RegisterExternalBuffer(ModeRenderData.TrianglePositions));
	if (OverlayInputs.VisibilityBuffer.IsValid() == false)
	{
		return;
	}

	if (ModeRenderData.AddSelectableVisibilityPassesFunc)
	{
		FDynamicMeshSelectableVisibilityInputs SelectableInputs;
		SelectableInputs.NumSelectables = ModeRenderData.NumSelectables;
		SelectableInputs.RegionRect = FIntRect(FIntPoint::ZeroValue, PixelSpace.ViewRect.Size());
		SelectableInputs.RegionRect.InflateRect(FMath::CeilToInt(GetDynamicMeshSelectableMaxPointSizePixels() * 0.5f));

		OverlayInputs.VisibleSelectableMask = GraphBuilder.CreateBuffer(
			FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), FMath::Max(1, FMath::DivideAndRoundUp(ModeRenderData.NumSelectables, 32))),
			TEXT("DynamicMeshSelection.VisibleSelectableMask"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(OverlayInputs.VisibleSelectableMask), 0u);

		ModeRenderData.AddSelectableVisibilityPassesFunc(
			GraphBuilder, SelectableInputs, OverlayInputs.VisibilityBuffer, OverlayInputs.VisibleSelectableMask);
	}

	OverlayInputs.SceneDepth = SceneDepth;

	const FDynamicMeshSelectableOverlayLayers OverlayLayers =
		ModeRenderData.AddOverlayPassesFunc(GraphBuilder, View, OverlayInputs);
	if (OverlayLayers.IsEmpty())
	{
		return;
	}

	FDynamicMeshSelectableOverlayComposePS::FParameters* ComposeParameters =
		GraphBuilder.AllocParameters<FDynamicMeshSelectableOverlayComposePS::FParameters>();
	ComposeParameters->View = View.ViewUniformBuffer;
	const int32 OverlayLayerCount = OverlayLayers.Num();
	check(OverlayLayerCount <= ComposeParameters->OverlayLayers.Num());
	for (int32 OverlayLayerIndex = 0; OverlayLayerIndex < OverlayLayerCount; ++OverlayLayerIndex)
	{
		ComposeParameters->OverlayLayers[OverlayLayerIndex] = OverlayLayers[OverlayLayerIndex];
	}
	ComposeParameters->EyeAdaptationBuffer = GraphBuilder.CreateSRV(RegisterEyeAdaptation(GraphBuilder, View));

	ComposeParameters->RenderTargets[0] = FRenderTargetBinding(SceneColor, ERenderTargetLoadAction::ELoad);

	FDynamicMeshSelectableOverlayComposePS::FPermutationDomain ComposePermutationVector;
	ComposePermutationVector.Set<FDynamicMeshSelectableOverlayLayerCount>(OverlayLayerCount);
	TShaderMapRef<FDynamicMeshSelectableOverlayComposePS> ComposePixelShader(
		GetGlobalShaderMap(View.GetShaderPlatform()), ComposePermutationVector);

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

} // namespace UE::Geometry
