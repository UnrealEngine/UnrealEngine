// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

#define UE_API NAVDRIVABLEPATH_API

namespace UE::NavDrivablePath
{
	/** Outward normal and offset of a polygon edge. A point is inside when Dot(Normal, Point) <= Offset. */
	struct FHalfPlane
	{
		FVector2D Normal = FVector2D::ZeroVector;
		double Offset = 0.;
		/** atan2 of Normal, so an arc test needs no trigonometry per edge. */
		double NormalAngle = 0.;

		double SignedDistance(const FVector2D& Point) const
		{
			return FVector2D::DotProduct(Normal, Point) - Offset;
		}
	};

	/**
	 * Circular arc from StartAngle sweeping SweepAngle around Center; a positive sweep increases the angle. Start and End lie on the
	 * circle at StartAngle and StartAngle + SweepAngle within rounding, so the tests that need them do no trigonometry.
	 */
	struct FArc
	{
		FVector2D Center = FVector2D::ZeroVector;
		double Radius = 0.;
		double StartAngle = 0.;
		double SweepAngle = 0.;
		FVector2D Start = FVector2D::ZeroVector;
		FVector2D End = FVector2D::ZeroVector;

		/** The arc with its ends computed from the angles. */
		static FArc FromAngles(const FVector2D& InCenter, const double InRadius, const double InStartAngle, const double InSweepAngle)
		{
			FArc Arc;
			Arc.Center = InCenter;
			Arc.Radius = InRadius;
			Arc.StartAngle = InStartAngle;
			Arc.SweepAngle = InSweepAngle;
			Arc.Start = Arc.GetPointAtAngle(InStartAngle);
			Arc.End = Arc.GetPointAtAngle(InStartAngle + InSweepAngle);
			return Arc;
		}

		FVector2D GetPointAtAngle(const double Angle) const
		{
			return Center + Radius * FVector2D(FMath::Cos(Angle), FMath::Sin(Angle));
		}
	};

	/** Planar tests shared by the arc path, the free space, and the lattice. Tolerances are distances. */
	namespace Planar
	{
		/** Inline capacity is DT_VERTS_PER_POLYGON, the most vertices a navmesh polygon has. */
		using FHalfPlanes = TArray<FHalfPlane, TInlineAllocator<6>>;

		/**
		 * Parameters where one primitive crosses polygon edges. Each shared edge of a union is found from both
		 * polygons, so the inline capacity covers a word through 15 polygons before it allocates.
		 */
		using FBoundaryCrossings = TArray<double, TInlineAllocator<32>>;

		/** Holds a closed interval of a primitive's parameter, within 0 to 1. */
		struct FParameterInterval
		{
			double Start = 0.;
			double End = 0.;
		};

		/** The inline capacity covers a primitive through a dozen polygons before it allocates. */
		using FParameterIntervals = TArray<FParameterInterval, TInlineAllocator<32>>;

		/** Pieces of one primitive inside one polygon; a half-plane removes at most three intervals from each. */
		using FParameterPieces = TArray<FParameterInterval, TInlineAllocator<8>>;

		/** A gap this small between covering intervals is rounding; polygons that share an edge overlap by the tolerance anyway. */
		constexpr double CoverageEpsilon = 1e-9;

		/** Crossing parameters this close are one crossing seen from two edges, or a ray through a shared vertex: DoSegmentsIntersect's end slack. */
		constexpr double DuplicateCrossingEpsilon = 1e-9;

		/** A wrapped angle this close to 2 pi is rounding noise below zero, not a full turn. */
		constexpr double FullTurnEpsilon = 1e-9;

		/** Fewest vertices a polygon has: a triangle. */
		constexpr int32 MinPolygonVertexCount = 3;

		/** Where a box lies against a convex polygon. */
		enum class EBoxPlacement : uint8
		{
			/** Every point of the box is inside, within Tolerance. */
			Inside,
			/** One half-plane holds the whole box outside, beyond Tolerance. */
			Outside,
			Crossing,
		};

		/**
		 * Wraps an angle to at least 0 and below 2 pi; an angle within FullTurnEpsilon of a full turn wraps to 0, so rounding noise below zero
		 * never becomes a full circle.
		 */
		UE_API double WrapToTwoPi(double Angle);

		/** Wraps an angle to the range atan2 returns, from -pi to pi, by subtracting whole turns. */
		UE_API double WrapToPi(double Angle);

		/** True when Angle lies on the arc that starts at StartAngle and sweeps SweepAngle (signed). */
		UE_API bool IsAngleWithinSweep(double Angle, double StartAngle, double SweepAngle);

		/**
		 * True when the direction from the arc's center to Point lies within the sweep, by two cross products against the arc's
		 * ends; a point within FullTurnEpsilon before the start counts, as it does for IsAngleWithinSweep.
		 */
		UE_API bool IsPointWithinSweep(const FArc& Arc, const FVector2D& Point);

		/** Twice the signed area of the polygon; positive when the vertices wind with increasing angle. */
		UE_API double SignedDoubleArea(TConstArrayView<FVector2D> Vertices);

		/** Outward half-planes of a convex polygon in either winding. Degenerate edges are skipped. */
		UE_API void BuildHalfPlanes(TConstArrayView<FVector2D> Vertices, FHalfPlanes& OutHalfPlanes);

		UE_API bool IsPointInside(TConstArrayView<FHalfPlane> HalfPlanes, const FVector2D& Point, double Tolerance);

		/**
		 * True when segments A-B and C-D intersect, with DuplicateCrossingEpsilon of slack at the ends so a hit on a shared vertex is found
		 * from both edges. OutParameterAB is the parameter along A-B, OutParameterCD along C-D, both clamped to 0 to 1 and written only on a hit.
		 */
		UE_API bool DoSegmentsIntersect(const FVector2D& A
			, const FVector2D& B
			, const FVector2D& C
			, const FVector2D& D
			, double& OutParameterAB
			, double& OutParameterCD);

		UE_API double DistancePointToSegment(const FVector2D& Point, const FVector2D& A, const FVector2D& B);

		/** Zero when the segments touch, else the least endpoint-to-segment distance. */
		UE_API double DistanceSegmentToSegment(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D);

		/** Least distance between a convex polygon (its vertices and their half-planes) and the segment A-B; zero when they touch or cross. */
		UE_API double DistancePolygonToSegment(TConstArrayView<FVector2D> Vertices
			, TConstArrayView<FHalfPlane> HalfPlanes
			, const FVector2D& A
			, const FVector2D& B);

		/** Parameters from 0 to 1 along A-B where it crosses an edge of the polygon. */
		UE_API void AppendSegmentBoundaryCrossings(const FVector2D& A
			, const FVector2D& B
			, TConstArrayView<FVector2D> PolygonVertices
			, FBoundaryCrossings& InOutParameters);

		/** Box of the arc: its ends plus the circle extremes the sweep passes. */
		UE_API FBox2D GetArcBounds(const FArc& Arc);

		/** Places the box against the polygon with two dot products per half-plane. */
		UE_API EBoxPlacement ClassifyBox(TConstArrayView<FHalfPlane> HalfPlanes, const FBox2D& Box, double Tolerance);

		/** Appends the interval of A-B inside the convex polygon, within Tolerance, when there is one. */
		UE_API void AppendSegmentInsideIntervals(const FVector2D& A
			, const FVector2D& B
			, TConstArrayView<FHalfPlane> HalfPlanes
			, double Tolerance
			, FParameterIntervals& InOutIntervals);

		/** Appends the intervals of the arc inside the convex polygon, within Tolerance; an arc can enter a polygon more than once. */
		UE_API void AppendArcInsideIntervals(const FArc& Arc
			, TConstArrayView<FHalfPlane> HalfPlanes
			, double Tolerance
			, FParameterIntervals& InOutIntervals);

		/** Unit normal of the edge A-B pointing against Direction, so toward the start of a probe along Direction; unset for a degenerate edge. */
		UE_API TOptional<FVector2D> GetEdgeNormalAgainst(const FVector2D& A, const FVector2D& B, const FVector2D& Direction);

		/** Removes the open interval Start to End from sorted disjoint pieces, splitting a piece that spans it. */
		UE_API void RemoveOpenInterval(FParameterPieces& InOutPieces, double Start, double End);

		inline FBox2D GetSegmentBounds(const FVector2D& A, const FVector2D& B)
		{
			return FBox2D(FVector2D::Min(A, B), FVector2D::Max(A, B));
		}

		/** Rotates the direction by -90 degrees, to the driver's left in world space (Z up), the side EArcPathPrimitive::TurnLeft turns to. */
		inline FVector2D LeftOf(const FVector2D& Direction)
		{
			return FVector2D(Direction.Y, -Direction.X);
		}

		inline FVector2D LeftOfHeading(const double HeadingInRadians)
		{
			return FVector2D(FMath::Sin(HeadingInRadians), -FMath::Cos(HeadingInRadians));
		}
	}
}

#undef UE_API
