// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

struct FSlateToolPaintArgs;

/**
 * Paints a circular cursor at the pointer position to show the canvas' brush color and size.
 * Paints nothing when the pointer is away from the canvas, or if cursor size is zero.
 * Returns the last layer painted to.
 */
UE_API int32 PaintBrushCursor(const FSlateToolPaintArgs& InArgs);

} // UE::Doodle

#undef UE_API
