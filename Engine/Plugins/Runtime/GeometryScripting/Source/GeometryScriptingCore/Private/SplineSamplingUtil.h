// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "GeometryScript/PolyPathFunctions.h"
#include "Math/MathFwd.h"
#include "Templates/Function.h"

class USplineComponent;

/**
 * Shared implementation of the spline sampling described by FGeometryScriptSplineSamplingOptions
 */
namespace UE::Private::SplineSampling
{
	/** Get the sampling range, and whether it is a distance range (otherwise, assume it's a time range) */
	void GetRangeFromSamplingOptions(const USplineComponent* Spline, const FGeometryScriptSplineSamplingOptions& SamplingOptions, float& OutStart, float& OutEnd, bool& bOutIsDistanceRange);

	/** Convert a distance along the spline to a time. Distance is expected to lie within the spline's length; values past the end of a closed loop are not wrapped. */
	float DistanceToTime(const USplineComponent* Spline, float Distance, bool bConstantSpeed);

	/** Convert a Time parameter from a 'Constant Speed' to a 'Varying Speed' value, or vice versa */
	float SwitchTimeType(const USplineComponent* Spline, float Time, bool bWasConstantSpeed, bool bAllowWrappingIfClosed = true);

	/** Sample the spline with the "Uniform Distance" or "Uniform Time" spacing, reporting positions and/or times */
	bool IterateSamplesInRange(
		const USplineComponent* Spline,
		const FGeometryScriptSplineSamplingOptions& SamplingOptions,
		bool bWantPos,
		TFunctionRef<void(const FVector&)> PositionFunc,
		bool bWantTime,
		TFunctionRef<void(float)> TimeFunc);

	/**
	 * Sample the spline with the "Error Tolerance" spacing, reporting the position and distance along the spline of each sample.
	 * @return true if a whole loop was sampled, in which case the final point matching the first has been left out
	 */
	bool ErrorBasedSampleInRange(const USplineComponent* Spline, FGeometryScriptSplineSamplingOptions SamplingOptions, TArray<FVector>& OutPositions, TArray<double>& OutDistances);

	/**
	 * Sample the spline positions according to SamplingOptions.
	 * Replaces whatever OutPositions held; leaves empty if range contains 0 valid samples (e.g. a range with start > end)
	 */
	void SampleSplinePositions(const USplineComponent* Spline, const FGeometryScriptSplineSamplingOptions& SamplingOptions, TArray<FVector>& OutPositions);
}
