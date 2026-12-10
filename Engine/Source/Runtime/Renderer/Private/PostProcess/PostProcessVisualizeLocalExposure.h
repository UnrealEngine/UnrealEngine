// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PostProcess/PostProcessEndpoints.h"
#include "ScreenPass.h"

class FEyeAdaptationParameters;
class FLocalExposureParameters;

struct FExposureFusionData;

struct FVisualizeLocalExposureInputs
{
	FScreenPassTexture SceneColor;
	EDisplayColorEncoding SceneColorEncoding = EDisplayColorEncoding::OutputDevice;
	FScreenPassTextureSlice HDRSceneColor;

	FRDGBufferRef EyeAdaptationBuffer = nullptr;

	const FEyeAdaptationParameters* EyeAdaptationParameters = nullptr;
	const FLocalExposureParameters* LocalExposureParameters = nullptr;

	FRDGTextureRef LumBilateralGridTexture = nullptr;
	FRDGTextureRef BlurredLumTexture = nullptr;

	/** Null with the bilateral grid method. */
	const FExposureFusionData* ExposureFusionData = nullptr;
};

namespace UE::Renderer::LocalExposure
{
	/** Whether a request needs the local exposure passes, even if the view doesn't otherwise run them. */
	bool IsVisualizationRequested(const FViewInfo& View);

	/**
	 * Answers the PostProcess.LocalExposure.* endpoints of the view's local exposure method. Fails the requests when the method's local
	 * exposure passes didn't run.
	 */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeLocalExposureInputs& Inputs);
}
