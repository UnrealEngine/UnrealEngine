// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/LightingBakeGPU.h"

/**
 * Module-internal helpers of the lighting filter; not exported.
 */
namespace UE::TextureSynthesis::Baking
{
/** Derives the filter's shader constants from the settings. */
void ComputeLightingFilterConstants(const FLightingBakeSettings& Settings, FLightingFilterConstants& OutConstants);

/** The exact sRGB decoding in double, as the layer colors are converted. */
double SRGBDisplayToLinear(double Value);
}
