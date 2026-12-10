// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"

class FViewInfo;
class FMaterial;
struct FPostProcessMaterialRenderInput;

/** Constants of the Outline Lerp node that wrote the outline this frame. */
struct FOutlineMaterialConstants
{
	FVector3f LuminanceFactors = FVector3f(0.2126f, 0.7152f, 0.0722f);
	float DesaturationFraction = 0.0f;
	float LineScaleMax = 2.0f;
	float FocusFadeRadius = 0.0f;
};

/** What the post process chain hands to TSR for the outline. */
struct FOutlineInputs
{
	FScreenPassTexture SideOutput;
	FOutlineMaterialConstants Constants;
	const FMaterialRenderProxy* MaterialProxy = nullptr;

	bool IsValid() const { return SideOutput.IsValid(); }
};

BEGIN_SHADER_PARAMETER_STRUCT(FTSROutlineParameters, )
	SHADER_PARAMETER(FVector3f, LuminanceFactors)
	SHADER_PARAMETER(float, DesaturationFraction)
	SHADER_PARAMETER(float, LineScaleMax)
	SHADER_PARAMETER(float, FocusFadeRadius)
	SHADER_PARAMETER(float, SampleCountMultiplier)
	SHADER_PARAMETER(float, WeightClampingPixelSpeedAmplitude)
	SHADER_PARAMETER(float, RingFollowPixels)
	SHADER_PARAMETER(float, ResponsiveSampleCount)
	SHADER_PARAMETER(float, MovingObjectPixels)
	SHADER_PARAMETER(float, MovingSilhouetteThreshold)
	SHADER_PARAMETER(float, RotationErrorMultiplier)
	SHADER_PARAMETER(float, SlopeMultiplier)
	SHADER_PARAMETER(int32, Quality)
	SHADER_PARAMETER(int32, SlopeSource)
	SHADER_PARAMETER(float, InvWeightClampingPixelSpeed)
	SHADER_PARAMETER(float, HistoryHisteresis)
	SHADER_PARAMETER(int32, bValidPrevDepth)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, PrevDepthHistoryTexture)
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, PrevDepthInfo)
END_SHADER_PARAMETER_STRUCT()

/** The platform supports TSR and SM6, so the outline shaders are compiled and the path may run. */
bool IsOutlineSupported(EShaderPlatform Platform);

/** The TSR outline path runs on this view. */
bool IsTSROutlineEnabled(const FViewInfo& View);

/** The material contains an Outline Lerp node. */
bool HasOutlineMaterialNode(const FMaterial& Material);

/** First post process material of the chains that uses the Outline Lerp node, or nullptr; its node constants in OutConstants. */
const FPostProcessMaterialRenderInput* FindOutlineMaterial(const FViewInfo& View, bool bManualStencilTest, TArrayView<const FPostProcessMaterialRenderInput* const> BeforeDOF, TArrayView<const FPostProcessMaterialRenderInput* const> AfterDOF, FOutlineMaterialConstants& OutConstants, bool& bOutStencilTest);

/** Side output the Outline Lerp node writes for TSR. */
FRDGTextureRef CreateOutlineSideOutput(FRDGBuilder& GraphBuilder, FIntPoint Extent, bool bClear);

/** r.TSR.Outline.MovingSilhouetteThreshold. */
float GetTSROutlineMovingSilhouetteThreshold();

/** r.TSR.Outline.Quality: 0 = outline history at rendering resolution, 1 = at the TSR color history resolution. */
int32 GetTSROutlineQuality();

/** r.TSR.Outline.SlopeSource: 0 = depth taps in DecimateHistory, 1 = slope written by DilateVelocity. */
int32 GetTSROutlineSlopeSource();

float GetTSROutlineHistorySampleCount();
float GetTSROutlineVelocityWeightClampingSampleCount();

void SetupTSROutlineParameters(
	FTSROutlineParameters& OutParameters,
	const FOutlineMaterialConstants& Constants,
	float ColorHistorySampleCount,
	float ColorHistoryHisteresis,
	float InvWeightClampingPixelSpeed,
	bool bValidPrevDepth,
	FRDGTextureRef SceneDepthTexture,
	FRDGTextureRef PrevDepthHistoryTexture,
	FIntRect PrevInputViewportRect);
