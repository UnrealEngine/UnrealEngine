// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Geometry/DoodleGeoSmoothing.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Runs one Chaikin pass, keeping the values before the base index. Returns the index of the first value it wrote. */
template<typename T>
int32 SmoothValues(TConstArrayView<T> InValues, int32 InBaseIndex, TArray<T>& OutValues)
{
	// No corner to cut
	if (InValues.Num() < 3)
	{
		OutValues.Reset(InValues.Num());
		OutValues.Append(InValues);
		return 0;
	}

	const int32 LastPointIndex = InValues.Num() - 1;

	// Only what a previous call already wrote can be kept, so anything past that has to be rebuilt
	const int32 BaseIndex = FMath::Clamp(InBaseIndex, 0, OutValues.Num());

	OutValues.SetNum(2 * LastPointIndex);

	if (BaseIndex == 0)
	{
		OutValues[0] = InValues[0];
	}

	const int32 StartPointIndex = FMath::Max(1, (BaseIndex + 1) / 2);

	for (int32 PointIndex = StartPointIndex; PointIndex < LastPointIndex; ++PointIndex)
	{
		constexpr float Alpha = 0.25f;
		OutValues[PointIndex * 2 - 1] = FMath::Lerp(InValues[PointIndex], InValues[PointIndex - 1], Alpha);
		OutValues[PointIndex * 2] = FMath::Lerp(InValues[PointIndex], InValues[PointIndex + 1], Alpha);
	}

	OutValues.Last() = InValues[LastPointIndex];

	// The loop wrote the values from its first point on, and the last value is always written
	return BaseIndex == 0 ? 0 : FMath::Min(2 * StartPointIndex - 1, OutValues.Num() - 1);
}

template<typename T>
int32 SmoothValues(TConstArrayView<T> InValues, int32 InCachedCount, TArrayView<TArray<T>> InOutResults)
{
	TConstArrayView<T> PassInput = InValues;
	int32 FirstWrittenIndex = 0;

	int32 CachedIndex = InCachedCount - 1;
	for (TArray<T>& PassOutput : InOutResults)
	{
		// The last entry of the previous output held its endpoint, which more points replace
		CachedIndex = FMath::Min(2 * CachedIndex - 2, PassOutput.Num() - 2);
		FirstWrittenIndex = SmoothValues(PassInput, CachedIndex + 1, PassOutput);
		PassInput = PassOutput;
	}
	return FirstWrittenIndex;
}

} // Anonymous namespace
} // Private

int32 SmoothPoints(TConstArrayView<FVector2f> InPoints, int32 InCachedPointCount, TArrayView<TArray<FVector2f>> InOutResults)
{
	return Private::SmoothValues(InPoints, InCachedPointCount, InOutResults);
}

int32 SmoothPointScalars(TConstArrayView<float> InValues, int32 InCachedValueCount, TArrayView<TArray<float>> InOutResults)
{
	return Private::SmoothValues(InValues, InCachedValueCount, InOutResults);
}

} // UE::Doodle
