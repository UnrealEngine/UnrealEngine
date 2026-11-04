// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#define UE_API ANIMGENOFFLINE_API

struct FAnimGenOfflineReductionSettings;

namespace UE::AnimGenOffline
{
	class UE_API FAnimGenOfflineSplineHelpers
	{
	public:
		// Linear polyline points.
		struct FLinearSplinePoint
		{
			FVector Position;
			FQuat Rotation;
		};

		// The point reduction settings.
		struct FReductionSettings
		{
			// The maximum allowed positional error, in distance units (cm).
			double MaxPositionError = 0.1;

			// The maximum allowed rotational error, in degrees.
			double MaxRotationError = 0.1;

			// Shall we take the rotations into account during reduction? Set this to false to ignore rotation values.
			bool bUseRotations = true;
		};

		// Reduce a set of points on a linear poly line.
		static void ReducePointsLinear(const TArray<FLinearSplinePoint>& InPoints,
		                               TArray<FLinearSplinePoint>& OutPoints,
		                               const FReductionSettings& ReductionSettings);

		// Reduce a set of transforms that form a poly line.
		// This is done in-place, so the Transforms parameter is both input and output. Only position and
		// rotation survive the reduction, every output transform carries unit scale.
		static void ReduceTransformsLinear(TArray<FTransform>& Transforms, const FReductionSettings& ReductionSettings);
		static void ReduceTransformsLinear(TArray<FTransform>& Transforms, const FAnimGenOfflineReductionSettings& ReductionSettings);
	};
} // namespace UE::AnimGenOffline

#undef UE_API
