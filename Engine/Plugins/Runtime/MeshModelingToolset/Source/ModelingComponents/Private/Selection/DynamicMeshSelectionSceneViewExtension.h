// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Transform.h"
#include "RenderGraphFwd.h"
#include "SceneViewExtension.h"
#include "Selection/DynamicMeshSelectables.h"
#include "Selection/DynamicMeshSelectionPixelSpace.h"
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
	void SetSelectable(FDynamicMeshSelectableModeRenderDataPtr ModeRenderData);
	void SetSelection(FDynamicMeshSelectableBitMaskGPUPtr Mask);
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
		FDynamicMeshSelectableModeRenderDataPtr ModeRenderData;
		FDynamicMeshSelectableBitMaskGPUPtr SelectionMask;
		FDynamicMeshSelectableBitMaskGPUPtr HoverMask;

		bool CanDraw() const
		{
			return bVisible && ModeRenderData.IsValid() && ModeRenderData->IsValid()
				&& SelectionMask.IsValid() && HoverMask.IsValid();
		}
	};

	void Draw_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef SceneColor);
	void DrawRenderables_RenderThread(
		FRDGBuilder& GraphBuilder, const FSceneView& View, const FDynamicMeshSelectionPixelSpace& PixelSpace,
		FRDGTextureRef OverlayColor);

	FDisplayState DisplayState;
	bool bDisplayDirty = false;
	FDisplayState DisplayState_RenderThread;
};

} // namespace UE::Geometry
