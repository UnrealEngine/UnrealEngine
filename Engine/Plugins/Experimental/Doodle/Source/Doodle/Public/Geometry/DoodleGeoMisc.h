// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "Math/MathFwd.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/**
 * Runs one Chaikin corner cutting pass over the input, writing based on a base index to allow for incremental chaikin pass.
 * A base index of 0 would mean a chaikin pass on all points.
 */
UE_INTERNAL UE_API void SmoothPoints(TConstArrayView<FVector2f> InPoints, int32 InBaseIndex, TArray<FVector2f>& OutPoints);

/**
 * Runs one Chaikin pass per entry of InOutResults, each over the result of the one before it, the last entry holding the final result.
 * Only the tail that the points past InCachedPointCount reach is rebuilt, so the entries have to be kept between calls.
 */
UE_INTERNAL UE_API void SmoothPoints(TConstArrayView<FVector2f> InPoints, int32 InCachedPointCount, TArrayView<TArray<FVector2f>> InOutResults);

} // UE::Doodle

#undef UE_API
