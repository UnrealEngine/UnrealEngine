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
	FDynamicMeshSelectionSceneViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld);

	void SetVisible(bool bVisible);
	void SetStyle(const FGeometrySelectionVisualizerStyle& Style);
	void SetLocalToWorld(const FTransform& LocalToWorld);
	void SetSelectable(FDynamicMeshSelectableModeData::FRenderDataPtr ModeRenderData);
	void SetSelection(FDynamicMeshSelectableBitMaskGPUPtr Mask, FDynamicMeshSelectableSoftWeightsGPUPtr SoftWeights);
	void SetHover(FDynamicMeshSelectableBitMaskGPUPtr Mask);

	virtual void PostCreateSceneRenderer(const FSceneViewFamily& InViewFamily, ISceneRenderer* Renderer) override;

	virtual void PrePostProcessPass_RenderThread(
		FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs) override;

	virtual void PrePostProcessPassMobile_RenderThread(
		FRDGBuilder& GraphBuilder, const FSceneView& View, const FMobilePostProcessingInputs& Inputs) override;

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
		FRDGBuilder& GraphBuilder,
		const FSceneView& View,
		FRDGTextureRef SceneColor,
		FRDGTextureRef SceneDepth);

	FDisplayState DisplayState;
	bool bDisplayDirty = false;

	FDisplayState DisplayState_RenderThread;
};

} // namespace UE::Geometry
