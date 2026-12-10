// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Components/SplineComponent.h"

/**
 * Read-only spline interface for water body splines.
 */
class IWaterSpline
{
public:
	virtual ~IWaterSpline() = default;

	/** Returns the world-space transform of the spline. */
	virtual FTransform GetSplineTransform() const = 0;

	/** Returns the underlying spline curve data. */
	virtual FSplineCurves GetSplineCurves() const = 0;

	/** Returns the default up vector of the spline in the requested coordinate space. */
	virtual FVector GetDefaultUpVector(ESplineCoordinateSpace::Type CoordinateSpace = ESplineCoordinateSpace::World) const = 0;

	/** Returns the number of control points along the spline. */
	virtual int32 GetNumberOfSplinePoints() const = 0;

	/** Returns the total arc length of the spline. */
	virtual float GetSplineLength() const = 0;

	/** Returns a named per-point metadata float property (such as depth or velocity) at the given spline point. */
	virtual float GetFloatPropertyAtSplinePoint(int32 PointIndex, FName PropertyName) const { return 0.0f; }

	/** Evaluates the spline position at the given arc-length distance. */
	virtual FVector GetLocationAtDistanceAlongSpline(float Distance, ESplineCoordinateSpace::Type CoordinateSpace = ESplineCoordinateSpace::World) const = 0;

	/** Approximates the spline as a polyline within the given squared error tolerance. */
	virtual bool ConvertSplineToPolyLine(ESplineCoordinateSpace::Type CoordinateSpace, float MaxSquareDistanceFromSpline, TArray<FVector>& OutPoints) const = 0;
};
