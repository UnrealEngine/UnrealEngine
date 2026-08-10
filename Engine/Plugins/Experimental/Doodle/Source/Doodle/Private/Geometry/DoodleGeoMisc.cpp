// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoMisc.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

namespace UE::Doodle
{

void SmoothPoints(TConstArrayView<FVector2f> InPoints, int32 InBaseIndex, TArray<FVector2f>& OutPoints)
{
	// No corner to cut
	if (InPoints.Num() < 3)
	{
		OutPoints.Reset(InPoints.Num());
		OutPoints.Append(InPoints);
		return;
	}

	const int32 LastPointIndex = InPoints.Num() - 1;

	// Only what a previous call already wrote can be kept, so anything past that has to be rebuilt
	const int32 BaseIndex = FMath::Clamp(InBaseIndex, 0, OutPoints.Num());

	OutPoints.SetNum(2 * LastPointIndex);

	if (BaseIndex == 0)
	{
		OutPoints[0] = InPoints[0];
	}

	const int32 StartPointIndex = FMath::Max(1, (BaseIndex + 1) / 2);

	for (int32 PointIndex = StartPointIndex; PointIndex < LastPointIndex; ++PointIndex)
	{
		constexpr float Alpha = 0.25f;
		OutPoints[PointIndex * 2 - 1] = FMath::Lerp(InPoints[PointIndex], InPoints[PointIndex - 1], Alpha);
		OutPoints[PointIndex * 2] = FMath::Lerp(InPoints[PointIndex], InPoints[PointIndex + 1], Alpha);
	}

	OutPoints.Last() = InPoints[LastPointIndex];
}

void SmoothPoints(TConstArrayView<FVector2f> InPoints, int32 InCachedPointCount, TArrayView<TArray<FVector2f>> InOutResults)
{
	TConstArrayView<FVector2f> PassInput = InPoints;

	int32 CachedIndex = InCachedPointCount - 1;
	for (TArray<FVector2f>& PassOutput : InOutResults)
	{
		CachedIndex = FMath::Min(2 * CachedIndex - 2, PassOutput.Num() - 1);
		SmoothPoints(PassInput, CachedIndex + 1, PassOutput);
		PassInput = PassOutput;
	}
}

} // UE::Doodle
