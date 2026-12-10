// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

/**
 * The material texture mip bias a temporally upscaled view applies for the given primary
 * resolution fraction. Reads the calling thread's r.ViewTextureMipBias.* cvar shadows.
 */
RENDERER_API float ComputeAutomaticViewMipBias(float EffectivePrimaryResolutionFraction);
