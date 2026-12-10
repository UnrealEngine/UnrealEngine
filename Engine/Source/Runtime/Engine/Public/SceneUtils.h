// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 *
 * This file contains the various draw mesh macros that display draw calls
 * inside of PIX.
 */

// Colors that are defined for a particular mesh type
// Each event type will be displayed using the defined color
#pragma once

#include "RenderSceneUtils.h"
#include "RHIFeatureLevel.h"
#include "UObject/ObjectMacros.h"

#include "SceneUtils.generated.h"

ENGINE_API DECLARE_LOG_CATEGORY_EXTERN(LogSceneUtils, Log, All);

/** Used by rendering project settings. */
UENUM()
enum EAntiAliasingMethod : int
{
	AAM_None UMETA(DisplayName = "None"),
	AAM_FXAA UMETA(DisplayName = "Fast Approximate Anti-Aliasing (FXAA)"),
	AAM_TemporalAA UMETA(DisplayName = "Temporal Anti-Aliasing (TAA)"),
	/** Only supported with forward shading.  MSAA sample count is controlled by r.MSAACount. */
	AAM_MSAA UMETA(DisplayName = "Multisample Anti-Aliasing (MSAA)"),
	AAM_TSR UMETA(DisplayName = "Temporal Super-Resolution (TSR)"),
	AAM_SMAA UMETA(DisplayName = "Subpixel Morphological Anti-Aliasing (SMAA)"),
	AAM_MAX,
};

/** Returns whether the anti-aliasing method use a temporal accumulation */
inline bool IsTemporalAccumulationBasedMethod(EAntiAliasingMethod AntiAliasingMethod)
{
	return AntiAliasingMethod == AAM_TemporalAA || AntiAliasingMethod == AAM_TSR;
}

ENGINE_API EAntiAliasingMethod GetDefaultAntiAliasingMethod(const FStaticFeatureLevel InFeatureLevel);

ENGINE_API const TCHAR* GetShortAntiAliasingName(EAntiAliasingMethod AntiAliasingMethod);

ENGINE_API uint32 GetDefaultMSAACount(const FStaticFeatureLevel InFeatureLevel, uint32 PlatformMaxSampleCount = 8);

enum class ECustomDepthMode : uint8
{
	// Custom depth is disabled.
	Disabled,

	// Custom depth is enabled.
	Enabled,

	// Custom depth is enabled and uses stencil.
	EnabledWithStencil,
};

ENGINE_API extern ECustomDepthMode GetCustomDepthMode();

inline bool IsCustomDepthPassEnabled()
{
	return GetCustomDepthMode() != ECustomDepthMode::Disabled;
}
