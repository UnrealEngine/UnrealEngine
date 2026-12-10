// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Scene.h"
#include "RenderGraphFwd.h"
#include "ScreenPass.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "HDRVisualization.generated.h"

class FViewInfo;

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

/** FResponse::Data of PostProcess.EyeAdaptation. Values in EV100 are converted from the settings, which may be in log2 luminance. */
USTRUCT()
struct FEyeAdaptationResponseData
{
	GENERATED_BODY()

	UPROPERTY()
	TEnumAsByte<EAutoExposureMethod> AutoExposureMethod = EAutoExposureMethod::AEM_Manual;

	/** Whether the histogram and average luminance measure illuminance rather than scene color luminance. */
	UPROPERTY()
	bool bUsesIlluminance = false;

	/** In percent: the part of the histogram below LowPercent and above HighPercent is ignored for the average. */
	UPROPERTY()
	float LowPercent = 0.0f;

	UPROPERTY()
	float HighPercent = 0.0f;

	/** The range the average scene luminance is clamped to, in EV100. */
	UPROPERTY()
	float MinBrightnessEV100 = 0.0f;

	UPROPERTY()
	float MaxBrightnessEV100 = 0.0f;

	/** In f-stops per second. */
	UPROPERTY()
	float SpeedUp = 0.0f;

	UPROPERTY()
	float SpeedDown = 0.0f;

	/** Of the previous frame, read back to the CPU, in EV100. */
	UPROPERTY()
	float AverageSceneEV100 = 0.0f;

	/** In f-stops. */
	UPROPERTY()
	float ExposureCompensationSettings = 0.0f;

	/** From the exposure compensation curve at AverageSceneEV100, in f-stops. */
	UPROPERTY()
	float ExposureCompensationCurve = 0.0f;

	/** The range of the histogram's buckets, in EV100. */
	UPROPERTY()
	float HistogramMinEV100 = 0.0f;

	UPROPERTY()
	float HistogramMaxEV100 = 0.0f;

	/** The scale applied to scene color before post processing. */
	UPROPERTY()
	float PreExposure = 1.0f;
};

/** Whether the illuminance meter of VisualizeHDR works in the view: it needs the deferred renderer's material buffers. */
bool IsIlluminanceMeterSupportedByView(const FViewInfo& View);

namespace UE::Renderer::EyeAdaptation
{
	inline const FLazyName EyeAdaptationEndpoint(TEXT("PostProcess.EyeAdaptation"));

	/** The outputs of PostProcess.EyeAdaptation. */
	inline const FLazyName ExposureEndpointOutput(TEXT("Exposure"));
	inline const FLazyName HistogramEndpointOutput(TEXT("Histogram"));
	inline const FLazyName IlluminanceEndpointOutput(TEXT("Illuminance"));

	/** The intermediates of the post processing chain the endpoints answer with. The chain leaves those it doesn't produce invalid. */
	struct FEndpointInputs
	{
		FRDGBufferRef EyeAdaptationBuffer = nullptr;

		/** Desktop. */
		FRDGTextureRef HistogramTexture = nullptr;

		/** Mobile. */
		FRDGBufferRef HistogramBuffer = nullptr;

		FScreenPassTexture Illuminance;
	};

	/**
	 * Whether the view has requests for PostProcess.EyeAdaptation, which then computes a histogram even when auto exposure doesn't use
	 * one. Auto exposure doesn't read that histogram, so the request doesn't change the exposure.
	 */
	bool IsEyeAdaptationEndpointRequested(const FViewInfo& View);

	/** Answers the endpoints. Called by post processing with the other scene color endpoints. */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FEndpointInputs& Inputs);
}

/**
 * The HDR view mode of FRenderTargetViewModeCompositor: translates the VisualizeHDR show flag to requests for PostProcess.EyeAdaptation
 * and PostProcess.SceneColorBeforeTonemap, and draws the histogram, the luminance and illuminance meters, and the settings over the view.
 * The illuminance meter reads the white patch the show flag stamps into the GBuffer, see DebugProbeRendering.cpp.
 */
namespace UE::Renderer::EyeAdaptation::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
