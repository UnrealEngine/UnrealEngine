// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Misc/Optional.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

struct FSlateToolPaintArgs;

/**
 * Paints a circular cursor at the pointer position to show the canvas' brush color and size.
 * InSize (view box space) is shown instead of the brush size when set, e.g. the width a stroke is being drawn at.
 * InFillColor is shown instead of the brush color when set.
 * Paints nothing when the pointer is away from the canvas, or if cursor size is zero.
 * Returns the last layer painted to.
 */
UE_API int32 PaintBrushCursor(const FSlateToolPaintArgs& InArgs, TOptional<float> InSize = {}, TOptional<FLinearColor> InFillColor = {});

} // UE::Doodle

#undef UE_API
