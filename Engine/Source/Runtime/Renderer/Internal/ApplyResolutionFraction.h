// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Math/MathFwd.h"

/**
 * The renderer's screen-percentage rounding: scales a view size by a resolution fraction,
 * rounding each axis up so any valid fraction yields a size of at least 1x1.
 */
RENDERER_API FIntPoint ApplyResolutionFraction(const FIntPoint& UnscaledViewSize, float ResolutionFraction);
