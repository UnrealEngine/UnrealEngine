// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Transform.h"
#include "RenderGraphFwd.h"
#include "SceneViewExtension.h"
#include "Selection/DynamicMeshSelectables.h"
#include "Selection/GeometrySelectionVisualizer.h"

namespace UE::Geometry
{

class FDynamicMeshSelectionSceneViewExtension : public FWorldSceneViewExtension
{
public:
	FDynamicMeshSelectionSceneViewExtension(const FAutoRegister& InAutoRegister, UWorld* InWorld);

	void SetVisible(bool bInVisible);
	void SetStyle(const FGeometrySelectionVisualizerStyle& InStyle);
	void SetLocalToWorld(const FTransform& InLocalToWorld);
	void SetSelectable(FDynamicMeshSelectableModeData::FRenderDataPtr InModeRenderData);
	void SetSelection(FDynamicMeshSelectableBitMaskGPUPtr InMask, FDynamicMeshSelectableSoftWeightsGPUPtr InSoftWeights);
	void SetHover(FDynamicMeshSelectableBitMaskGPUPtr InMask);

	virtual void PostCreateSceneRenderer(const FSceneViewFamily& InViewFamily, ISceneRenderer* InRenderer) override;

	virtual void PrePostProcessPass_RenderThread(
		FRDGBuilder& InOutGraphBuilder, const FSceneView& InView, const FPostProcessingInputs& InPostProcessInputs) override;

	virtual void PrePostProcessPassMobile_RenderThread(
		FRDGBuilder& InOutGraphBuilder, const FSceneView& InView, const FMobilePostProcessingInputs& InPostProcessInputs) override;

private:
	struct FDisplayState
	{
		bool bVisible = false;
		FGeometrySelectionVisualizerStyle Style;
		FTransform LocalToWorld = FTransform::Identity;

		FDynamicMeshSelectableModeData::FRenderDataPtr ModeRenderData;
		FDynamicMeshSelectableBitMaskGPUPtr SelectionMask;
		FDynamicMeshSelectableBitMaskGPUPtr HoverMask;
		FDynamicMeshSelectableSoftWeightsGPUPtr SoftWeights;

		bool CanRenderOverlay_RenderThread() const
		{
			return bVisible && ModeRenderData.IsValid() && ModeRenderData->AddOverlayPassesFunc
				&& ModeRenderData->TrianglePositions.IsValid();
		}
	};

	void RenderOverlay_RenderThread(
		FRDGBuilder& InOutGraphBuilder,
		const FSceneView& InView,
		FRDGTextureRef InOutSceneColor,
		FRDGTextureRef InSceneDepth);

	FDisplayState DisplayState;
	bool bDisplayDirty = false;

	FDisplayState DisplayState_RenderThread;
};

} // namespace UE::Geometry
