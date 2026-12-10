// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Vector.h"
#include "VectorTypes.h"
#include "OrientedBoxTypes.h"

namespace UE
{
namespace Geometry
{

	enum EBox2FitCriteria
	{
		Area,
		Perimeter
	};


	/**
	 * Use the rotating calipers algorithm to find a best-fit oriented bounding box of a point set.
	 * Note it internally computes a 2D convex hull of a point set, and is currently O(n log n) in the number of points.
	 *
	 * @param Points		The points to fit
	 * @param FitFn			Function from (Width, Height) -> Fit metric; The box with the lowest fit metric will be chosen
	 * @return				A best-fit TOrientedBox2 that contains the points
	 */
	template <typename RealType>
	TOrientedBox2<RealType> GEOMETRYCORE_API FitOrientedBox2Points(TArrayView<const TVector2<RealType>> Points, TFunctionRef<RealType(RealType, RealType)> FitFn);

	/**
	 * Use the rotating calipers algorithm to find a best-fit oriented bounding box of a point set.
	 * Note it internally computes a 2D convex hull of a point set, and is currently O(n log n) in the number of points.
	 * 
	 * @param Points		The points to fit
	 * @param FitMethod		What criteria to optimize
	 * @return				A best-fit TOrientedBox2 that contains the points
	 */
	template <typename RealType>
	TOrientedBox2<RealType> FitOrientedBox2Points(TArrayView<const TVector2<RealType>> Points, EBox2FitCriteria FitMethod = EBox2FitCriteria::Area)
	{
		if (FitMethod == EBox2FitCriteria::Area)
		{
			return FitOrientedBox2Points(Points, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W * H;
				});
		}
		else // perimeter
		{
			return FitOrientedBox2Points(Points, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W + H; // Note: ok to skip constant factor
				});
		}
	}


	/**
	 * Fits an oriented bounding box to a point set by testing evenly spaced box angles in [0, pi/2), then refining around the best one.
	 * O(n * (NumAngles + NumRefineSteps)) in the number of points.
	 * Use FitOrientedBox2Points for the exact best box.
	 *
	 * @param Points			The points to fit
	 * @param FitFn				Function from (Width, Height) to fit metric. The box with the lowest metric is chosen. Must be symmetric: FitFn(W, H) == FitFn(H, W).
	 * @param NumAngles			Number of evenly spaced angles to test
	 * @param NumRefineSteps	Number of search steps that refine the best tested angle.
	 * @return					A TOrientedBox2 that contains the points. If Points isn't empty, box extents will be at least TMathUtil<RealType>::ZeroTolerance.
	 */
	template <typename RealType>
	TOrientedBox2<RealType> GEOMETRYCORE_API FitOrientedBox2PointsSampledAngles(TArrayView<const TVector2<RealType>> Points, TFunctionRef<RealType(RealType, RealType)> FitFn, int32 NumAngles = 24, int32 NumRefineSteps = 8);

	/** Version of FitOrientedBox2PointsSampledAngles that optimizes one of the EBox2FitCriteria. */
	template <typename RealType>
	TOrientedBox2<RealType> FitOrientedBox2PointsSampledAngles(TArrayView<const TVector2<RealType>> Points, EBox2FitCriteria FitMethod = EBox2FitCriteria::Area, int32 NumAngles = 24, int32 NumRefineSteps = 8)
	{
		if (FitMethod == EBox2FitCriteria::Area)
		{
			return FitOrientedBox2PointsSampledAngles(Points, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W * H;
				}, NumAngles, NumRefineSteps);
		}
		else // perimeter
		{
			return FitOrientedBox2PointsSampledAngles(Points, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W + H;
				}, NumAngles, NumRefineSteps);
		}
	}


	/**
	 * Use the rotating calipers algorithm to find a best-fit oriented bounding box of a simple polygon.
	 * Note the polygon should not be self-intersecting.  O(n) in the number of points.
	 *
	 * @param Polygon	The vertices of the simple polygon to fit
	 * @param FitFn		Function from (Width, Height) -> Fit metric; The box with the lowest fit metric will be chosen
	 * @return			A best-fit TOrientedBox2 that contains the points
	 */
	template <typename RealType>
	TOrientedBox2<RealType> GEOMETRYCORE_API FitOrientedBox2SimplePolygon(TArrayView<const TVector2<RealType>> Polygon, TFunctionRef<RealType(RealType, RealType)> FitFn);

	/**
	 * Use the rotating calipers algorithm to find a best-fit oriented bounding box of a simple polygon.
	 * Note the polygon should not be self-intersecting.  O(n) in the number of points.
	 *
	 * @param Polygon	The vertices of the simple polygon to fit
	 * @param FitMethod	What criteria to optimize
	 * @return			A best-fit TOrientedBox2 that contains the points
	 */
	template <typename RealType>
	TOrientedBox2<RealType> FitOrientedBox2SimplePolygon(TArrayView<const TVector2<RealType>> Polygon, EBox2FitCriteria FitMethod = EBox2FitCriteria::Area)
	{
		if (FitMethod == EBox2FitCriteria::Area)
		{
			return FitOrientedBox2SimplePolygon(Polygon, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W * H;
				});
		}
		else // perimeter
		{
			return FitOrientedBox2SimplePolygon(Polygon, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W + H; // Note: ok to skip constant factor
				});
		}
	}



	/**
	 * Use the rotating calipers algorithm to find a best-fit oriented bounding box of a convex hull.
	 *
	 * @param NumPts		Number of points in the convex hull
	 * @param GetHullPt		Function(hull point index) -> hull point
	 * @param FitFn			Function from (Width, Height) -> Fit metric; The box with the lowest fit metric will be chosen
	 * @return				A best-fit TOrientedBox2 that contains the points
	 */
	template <typename RealType>
	TOrientedBox2<RealType> GEOMETRYCORE_API FitOrientedBox2ConvexHull(int32 NumPts, TFunctionRef<TVector2<RealType>(int32)> GetHullPt, TFunctionRef<RealType(RealType, RealType)> FitFn);

	/**
	 * Use the rotating calipers algorithm to find a best-fit oriented bounding box of a convex hull.
	 *
	 * @param NumPts		Number of points in the convex hull
	 * @param GetHullPt		Function(hull point index) -> hull point
	 * @param FitMethod		What criteria to optimize
	 * @return				A best-fit TOrientedBox2 that contains the points
	 */
	template <typename RealType>
	TOrientedBox2<RealType> FitOrientedBox2ConvexHull(int32 NumPts, TFunctionRef<TVector2<RealType>(int32)> GetHullPt, EBox2FitCriteria FitMethod = EBox2FitCriteria::Area)
	{
		if (FitMethod == EBox2FitCriteria::Area)
		{
			return FitOrientedBox2ConvexHull(NumPts, GetHullPt, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W * H;
				});
		}
		else // perimeter
		{
			return FitOrientedBox2ConvexHull(NumPts, GetHullPt, (TFunctionRef<RealType(RealType, RealType)>)[](RealType W, RealType H) -> RealType
				{
					return W + H; // Note: ok to skip constant factor
				});
		}
	}

	// TODO: also have versions for a convex polygon input (+ a near-convex polygon version, that tolerates/fixes 'small' defects?)

} // end namespace Geometry
}// end namespace UE

