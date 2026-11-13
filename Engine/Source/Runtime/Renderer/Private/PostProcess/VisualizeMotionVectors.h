// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScreenPass.h"
#include "PostProcess/LensDistortion.h"
#include "PostProcess/PostProcessEndpoints.h"
#include "SceneRendering.h"


enum class EVisualizeMotionVectors : uint8
{
	ReprojectionAlignment,
	HasPixelAnimationFlag,
};

struct FVisualizeMotionVectorsInputs
{
	// [Optional] Render to the specified output. If invalid, a new texture is created and returned.
	FScreenPassRenderTarget OverrideOutput;

	FScreenPassTexture SceneColor;
	FScreenPassTexture SceneDepth;
	FScreenPassTexture SceneVelocity;

	// [Optional] Lens distortion applied on the scene color.
	FLensDistortionLUT LensDistortionLUT;

	// [Required for ReprojectionAlignment] The view state history that keeps SceneColor for the next frame. Each caller has its own, as they visualize different scene colors.
	FVisualizeMotionVectorsHistory FPreviousViewInfo::* History = nullptr;
};

FScreenPassTexture AddVisualizeMotionVectorsPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeMotionVectorsInputs& Inputs, EVisualizeMotionVectors Visualize);

namespace UE::Renderer::MotionVectors
{
	/** Answers PostProcess.MotionVectors with the reprojection alignment of Inputs.SceneColor, whose encoding is SceneColorEncoding. */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeMotionVectorsInputs& Inputs, EDisplayColorEncoding SceneColorEncoding);
}