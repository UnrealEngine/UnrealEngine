// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/**
 * The material texture mip bias a temporally upscaled view applies for the given primary
 * resolution fraction. Reads the calling thread's r.ViewTextureMipBias.* cvar shadows.
 */
RENDERER_API float ComputeAutomaticViewMipBias(float EffectivePrimaryResolutionFraction);
