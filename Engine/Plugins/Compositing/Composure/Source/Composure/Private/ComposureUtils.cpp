// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComposureUtils.h"
#include "ShowFlags/LightingShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"
#include "ShowFlags/ViewModeShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"

#include "ShowFlags.h"


// static
void FComposureUtils::SetEngineShowFlagsForPostprocessingOnly(FEngineShowFlags& EngineShowFlags)
{
	EngineShowFlags.AsMutable<FLightingShowFlags>().DynamicShadows = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().ReflectionEnvironment = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().ScreenSpaceReflections = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().ScreenSpaceAO = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().LightShafts = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().Lighting = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().SkyLighting = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().DeferredLighting = false;
	EngineShowFlags.AsMutable<FPrimitiveShowFlags>().Decals = false;
	EngineShowFlags.AsMutable<FPrimitiveShowFlags>().Translucency = false;
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().AntiAliasing = false;
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().TemporalAA = false;
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().MotionBlur = false;
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().Bloom = false;
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().EyeAdaptation = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().VolumetricFog = false;
	EngineShowFlags.AsMutable<FCoreShowFlags>().Atmosphere = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().Fog = false;
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().LocalExposure = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().GlobalIllumination = false;
	EngineShowFlags.AsMutable<FLightingShowFlags>().LumenReflections = false;

#if !UE_BUILD_OPTIMIZED_SHOWFLAGS
	// Development-only flags
	EngineShowFlags.AsMutable<FViewModeShowFlags>().ReflectionOverride = false;
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().DepthOfField = false;
#endif
}

// static
FVector2D FComposureUtils::GetRedGreenUVFactorsFromChromaticAberration(float ChromaticAberrationAmount)
{
	// Wavelength of primaries in nm
	const float PrimaryR = 611.3f;
	const float PrimaryG = 549.1f;
	const float PrimaryB = 464.3f;

	// Simple lens chromatic aberration is roughly linear in wavelength
	float ScaleR = 0.007f * (PrimaryR - PrimaryB);
	float ScaleG = 0.007f * (PrimaryG - PrimaryB);
	return FVector2D(1.0f / (1.0f + ChromaticAberrationAmount * ScaleR), 1.0f / (1.0f + ChromaticAberrationAmount * ScaleG));
}
