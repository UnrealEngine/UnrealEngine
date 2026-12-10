// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * Settings of the Stylization App's base stylization by multiscale detail suppression, with the app's names, ranges and
 * resolution rules. Ports the app's techniques.py (the multiscale technique and the color-area scale) and the start of
 * its apply_multiscale (multiscale.py). Pixel units refer to the 512 x 512 DHI input, as in the app.
 */
namespace UE::TextureSynthesis::Stylization
{
/** The six knobs of the multiscale technique, session keys in brackets. */
struct FMultiscaleSettings
{
	/** Fine-detail removal [remove_fine], 0 to 4. */
	float RemoveFine = 1.0f;
	/** Medium-detail removal [remove_medium], 0 to 4. */
	float RemoveMedium = 0.5f;
	/** Fine scale [small_radius], a whole number of pixels from 1 to 32. */
	int32 SmallRadius = 4;
	/** Medium scale [large_radius], a whole number of pixels from 2 to 128, above SmallRadius. */
	int32 LargeRadius = 16;
	/** Guide blur [guide_sigma], 0 to 16 pixels. */
	float GuideSigma = 2.0f;
	/** Guide regularization [epsilon], 1e-6 to 0.1, in squared normalized RGB units. */
	double Epsilon = 0.0009;
};

struct FBaseStylizationSettings
{
	FMultiscaleSettings Multiscale;
	/** Color-area scale [preservation_sigma], 1 to 128 pixels. */
	float PreservationSigma = 16.0f;

	/** The input must be a DHI albedo of this size; the parameters are pixel units at this size. */
	static constexpr int32 RequiredInputSize = 512;

	/** The app's validation of techniques.py validate_state for the multiscale technique. */
	UE_API bool Validate(FString& OutError) const;
};

/** The values apply_multiscale derives from the settings before filtering. */
struct FResolvedMultiscale
{
	/** max(1, RemoveFine, RemoveMedium). */
	double SmoothingScale = 1.0;
	/** round(radius * scale), halves to even, as Python's round. */
	int32 SmallRadius = 0;
	int32 LargeRadius = 0;
	/** Epsilon * scale^2. */
	float Epsilon = 0.0f;
	/** The removals clamped to at most 1. */
	float RemoveFine = 0.0f;
	float RemoveMedium = 0.0f;
	float GuideSigma = 0.0f;
	/** Both removals are 0: the app returns the source unchanged and skips color preservation. */
	bool bBypass = false;
};
}

#undef UE_API
