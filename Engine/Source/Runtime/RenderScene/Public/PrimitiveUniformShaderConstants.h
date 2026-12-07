// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/** Maximum number of custom lighting channels */
#define NUM_LIGHTING_CHANNELS 3

/** Returns mask for only channel 0  */
inline uint8 GetDefaultLightingChannelMask()
{
	return 1;
}

/** How much custom data a primitive can pass to its materials. FCustomPrimitiveData (Engine) has the same limits. */
struct FCustomPrimitiveDataLimits
{
	static constexpr int32 NumCustomPrimitiveDataFloat4s = 9; // Must match NUM_CUSTOM_PRIMITIVE_DATA in SceneData.ush
	static constexpr int32 NumCustomPrimitiveDataFloats = NumCustomPrimitiveDataFloat4s * 4;
};
