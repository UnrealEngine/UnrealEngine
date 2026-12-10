// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/NumericLimits.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathTypes.h"

namespace UE::NavDrivablePath
{
	struct FPolygonFreeSpace;
}

namespace UE::NavDrivablePath::Test
{
	/**
	 * Holds what the biarc smoother reads: a route of at least two points, the end states and the free space the result must stay
	 * inside, all outliving the call. MinTurnRadius is the radius aimed for; a fit may come out tighter, as MeasureArcPathQuality reports.
	 */
	struct FSmoothingInput
	{
		const FPolygonFreeSpace& FreeSpace;
		TConstArrayView<FVector2D> Route;
		FDirectedLocation2D Start;
		FDirectedLocation2D Goal;
		double MinTurnRadius = 0.;
	};

	enum class ESmoothingResult : uint8
	{
		/** OutPath is heading-continuous from Start to Goal and lies inside the free space. */
		Smoothed,
		/** No path could be built. OutPath is scratch. */
		NoGeometry,
		/** OutPath was built but a primitive leaves the free space. */
		LeftFreeSpace,
	};

	/** What SmoothWithBiarcChain varies between runs; the defaults are the cheapest configuration measured. */
	struct FBiarcChainSettings
	{
		/** Relaxation steps; 0 fits the shifted route as it is. */
		int32 NumGradientIterations = 0;
		/** Every this many samples becomes a biarc knot, its tangent spanning half a stride each way; samples lie SampleSpacingInRadii apart. */
		int32 KnotStride = 2;
		/** Fraction of the Laplacian a sample moves by per iteration; stable below 0.5. */
		double LaplacianStep = 0.2;
		/** Descent step of the curvature penalty, in sample spacings to the fourth power so the relaxation behaves alike at every scale. */
		double CurvatureStepInSpacings = 0.05;
	};

	/**
	 * Appends the equal-tangent biarc from State to To, two arcs meeting with a common tangent so both are tangent to the control polygon,
	 * and writes the end state, To within rounding. False when no such biarc reaches To's heading: a point behind the start on its heading
	 * line, which no arc reaches, To at the start with another heading, or a join falling on To, where the second arc would turn in place.
	 */
	bool TryAppendBiarc(FArcPath& InOutPath, const FDirectedLocation2D& State, const FDirectedLocation2D& To, FDirectedLocation2D& OutEnd);

	/**
	 * Shifts the route's corners out of their obstacles, resamples it every SampleSpacingInRadii and relaxes it for
	 * Settings.NumGradientIterations steps of Laplacian smoothing plus the descent of a curvature penalty above 1 / MinTurnRadius (the
	 * curvature term of Dolgov, Thrun, Montemerlo and Diebel 2008), dropping a step that leaves the free space. Then fits a chain of G1
	 * biarcs through every Settings.KnotStride-th sample, with central-difference tangents and the given headings at the ends.
	 */
	ESmoothingResult SmoothWithBiarcChain(const FSmoothingInput& Input, const FBiarcChainSettings& Settings, FArcPath& OutPath);

	/** Holds what the comparison table reports about one arc path. Lengths are world units. */
	struct FArcPathQuality
	{
		double Length = 0.;
		/** Holds the smallest arc radius; TNumericLimits<double>::Max() for a path of straights alone and for a sample no path was measured on. */
		double MinArcRadius = TNumericLimits<double>::Max();
		/** Holds the share of the length driven on arcs tighter than the target radius. */
		double FractionOfLengthBelowMinTurnRadius = 0.;
		/** Holds how far the farthest point of the path lies from the string-pulled route. */
		double MaxDistanceFromRoute = 0.;
		/** Counts the turns whose direction differs from the previous turn's, straights between them ignored. */
		int32 NumTurnSignChanges = 0;
		int32 NumPrimitives = 0;
	};

	/** Route needs at least one point. */
	FArcPathQuality MeasureArcPathQuality(const FArcPath& Path, TConstArrayView<FVector2D> Route, double MinTurnRadius);
}
