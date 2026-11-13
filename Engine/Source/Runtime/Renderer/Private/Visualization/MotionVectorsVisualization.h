// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "PostProcess/PostProcessEndpoints.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "MotionVectorsVisualization.generated.h"

class FViewInfo;

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

/** FResponse::Data of PostProcess.MotionVectors. */
USTRUCT()
struct FMotionVectorsVisualizationResponseData
{
	GENERATED_BODY()

	/** The encoding of the Color output, which is the encoding of the post processing chain's scene color. */
	UPROPERTY()
	EDisplayColorEncoding Encoding = EDisplayColorEncoding::OutputDevice;
};

namespace UE::Renderer::MotionVectors
{
	inline const FLazyName VisualizationEndpoint(TEXT("PostProcess.MotionVectors"));

	/** The output of PostProcess.MotionVectors. */
	inline const FLazyName VisualizationEndpointOutput(TEXT("Color"));

	/**
	 * Whether the render of the views has requests for PostProcess.MotionVectors, which then renders opaque velocity for it. Not
	 * translucency velocity: it also writes scene depth, so the request would change the rendered image.
	 */
	bool IsVisualizationEndpointRequested(TConstArrayView<FViewInfo> Views);
}

/**
 * The motion vector view mode of FRenderTargetViewModeCompositor: translates the VisualizeMotionVectors and VisualizeReprojection
 * show flags to requests for PostProcess.MotionVectors, and draws the result over the view.
 */
namespace UE::Renderer::MotionVectors::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
