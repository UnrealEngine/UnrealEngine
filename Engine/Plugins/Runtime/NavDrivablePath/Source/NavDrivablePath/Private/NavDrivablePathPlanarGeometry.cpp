// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathPlanarGeometry.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"

namespace UE::NavDrivablePath::Planar
{
	namespace
	{
		/** Segment pairs whose direction determinant (the lengths' product times the sine of their angle) is below this are treated as parallel. */
		constexpr double ParallelDeterminantEpsilon = 1e-12;

		/** Arcs sweeping less than this cross nothing. */
		constexpr double SweepEpsilon = 1e-12;

		/** Slack past the 0 to 1 range of an edge parameter, so a hit on a vertex is found from both edges. */
		constexpr double EdgeParameterEpsilon = DuplicateCrossingEpsilon;

		/** WrapToTwoPi of an angle already within one turn of the range, so the division is skipped. */
		double WrapWithinTurnToTwoPi(double Angle)
		{
			if (Angle < 0.)
			{
				Angle += UE_DOUBLE_TWO_PI;
			}

			return Angle >= UE_DOUBLE_TWO_PI - FullTurnEpsilon ? 0. : Angle;
		}
	}

	double WrapToTwoPi(const double Angle)
	{
		return WrapWithinTurnToTwoPi(FMath::Fmod(Angle, UE_DOUBLE_TWO_PI));
	}

	double WrapToPi(const double Angle)
	{
		constexpr double InverseTwoPi = 1. / UE_DOUBLE_TWO_PI;
		return Angle - FMath::FloorToDouble((Angle + UE_DOUBLE_PI) * InverseTwoPi) * UE_DOUBLE_TWO_PI;
	}

	bool IsAngleWithinSweep(const double Angle, const double StartAngle, const double SweepAngle)
	{
		if (FMath::Abs(SweepAngle) >= UE_DOUBLE_TWO_PI)
		{
			return true;
		}

		const double Relative = SweepAngle >= 0. ? WrapToTwoPi(Angle - StartAngle) : WrapToTwoPi(StartAngle - Angle);
		return Relative <= FMath::Abs(SweepAngle);
	}

	bool IsPointWithinSweep(const FArc& Arc, const FVector2D& Point)
	{
		const double Sweep = FMath::Abs(Arc.SweepAngle);
		if (Sweep >= UE_DOUBLE_TWO_PI)
		{
			return true;
		}

		// A non-negative cross product puts the point within a half turn past the start, or the end within a half turn past the point, in
		// the sweep's sense; a sweep over a half turn needs only one of the two. The start-side slack is FullTurnEpsilon times the squared radius.
		const double Sign = Arc.SweepAngle >= 0. ? 1. : -1.;
		const FVector2D Offset = Point - Arc.Center;
		const FVector2D StartOffset = Arc.Start - Arc.Center;
		const FVector2D EndOffset = Arc.End - Arc.Center;
		const double Slack = FullTurnEpsilon * Arc.Radius * Arc.Radius;
		const bool bPastStart = Sign * FVector2D::CrossProduct(StartOffset, Offset) >= -Slack;
		const bool bBeforeEnd = Sign * FVector2D::CrossProduct(Offset, EndOffset) >= 0.;
		if (Sweep > UE_DOUBLE_PI)
		{
			return bPastStart || bBeforeEnd;
		}

		// Under a half turn both products also pass the direction opposite a near-zero sweep, so the point must also lie on the ends' side.
		return bPastStart && bBeforeEnd && FVector2D::DotProduct(Offset, StartOffset + EndOffset) >= -Slack;
	}

	double SignedDoubleArea(const TConstArrayView<FVector2D> Vertices)
	{
		if (Vertices.IsEmpty())
		{
			return 0.;
		}

		// Offsets from the first vertex keep the products near the polygon's own size, so a small polygon far from the origin keeps its sign.
		const FVector2D& Origin = Vertices[0];
		double Area = 0.;
		for (int32 Index = 1; Index + 1 < Vertices.Num(); ++Index)
		{
			Area += FVector2D::CrossProduct(Vertices[Index] - Origin, Vertices[Index + 1] - Origin);
		}

		return Area;
	}

	void BuildHalfPlanes(const TConstArrayView<FVector2D> Vertices, FHalfPlanes& OutHalfPlanes)
	{
		OutHalfPlanes.Reset();
		const double OutwardSign = SignedDoubleArea(Vertices) >= 0. ? 1. : -1.;
		for (int32 Index = 0; Index < Vertices.Num(); ++Index)
		{
			const FVector2D& A = Vertices[Index];
			const FVector2D& B = Vertices[(Index + 1) % Vertices.Num()];
			const FVector2D Edge = B - A;
			const double Length = Edge.Size();
			if (Length < UE_DOUBLE_SMALL_NUMBER)
			{
				continue;
			}

			FHalfPlane& HalfPlane = OutHalfPlanes.AddDefaulted_GetRef();
			HalfPlane.Normal = OutwardSign * FVector2D(Edge.Y, -Edge.X) / Length;
			HalfPlane.Offset = FVector2D::DotProduct(HalfPlane.Normal, A);
			HalfPlane.NormalAngle = FMath::Atan2(HalfPlane.Normal.Y, HalfPlane.Normal.X);
		}
	}

	bool IsPointInside(const TConstArrayView<FHalfPlane> HalfPlanes, const FVector2D& Point, const double Tolerance)
	{
		for (const FHalfPlane& HalfPlane : HalfPlanes)
		{
			if (HalfPlane.SignedDistance(Point) > Tolerance)
			{
				return false;
			}
		}

		return true;
	}

	bool DoSegmentsIntersect(const FVector2D& A
		, const FVector2D& B
		, const FVector2D& C
		, const FVector2D& D
		, double& OutParameterAB
		, double& OutParameterCD)
	{
		const FVector2D DirectionAB = B - A;
		const FVector2D DirectionCD = D - C;
		const double Denominator = DirectionAB.X * DirectionCD.Y - DirectionAB.Y * DirectionCD.X;
		if (FMath::Abs(Denominator) < ParallelDeterminantEpsilon)
		{
			return false;
		}

		// Each parameter is a numerator over the denominator, so the range test runs on the numerators scaled to the denominator's
		// magnitude, and the divisions run only for a hit.
		const double Sign = Denominator < 0. ? -1. : 1.;
		const double AbsoluteDenominator = Sign * Denominator;
		const double MinNumerator = -EdgeParameterEpsilon * AbsoluteDenominator;
		const double MaxNumerator = (1. + EdgeParameterEpsilon) * AbsoluteDenominator;
		const FVector2D AC = C - A;
		const double NumeratorAB = Sign * (AC.X * DirectionCD.Y - AC.Y * DirectionCD.X);
		if (NumeratorAB < MinNumerator || NumeratorAB > MaxNumerator)
		{
			return false;
		}

		const double NumeratorCD = Sign * (AC.X * DirectionAB.Y - AC.Y * DirectionAB.X);
		if (NumeratorCD < MinNumerator || NumeratorCD > MaxNumerator)
		{
			return false;
		}

		OutParameterAB = FMath::Clamp(NumeratorAB / AbsoluteDenominator, 0., 1.);
		OutParameterCD = FMath::Clamp(NumeratorCD / AbsoluteDenominator, 0., 1.);
		return true;
	}

	double DistancePointToSegment(const FVector2D& Point, const FVector2D& A, const FVector2D& B)
	{
		const FVector2D AB = B - A;
		const double LengthSquared = AB.SizeSquared();
		const double Parameter = LengthSquared > 0. ? FMath::Clamp(FVector2D::DotProduct(Point - A, AB) / LengthSquared, 0., 1.) : 0.;
		return FVector2D::Distance(Point, A + AB * Parameter);
	}

	double DistanceSegmentToSegment(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D)
	{
		double ParameterAB = 0.;
		double ParameterCD = 0.;
		if (DoSegmentsIntersect(A, B, C, D, ParameterAB, ParameterCD))
		{
			return 0.;
		}

		return FMath::Min(
			FMath::Min(DistancePointToSegment(A, C, D), DistancePointToSegment(B, C, D))
			, FMath::Min(DistancePointToSegment(C, A, B), DistancePointToSegment(D, A, B)));
	}

	double DistancePolygonToSegment(const TConstArrayView<FVector2D> Vertices
		, const TConstArrayView<FHalfPlane> HalfPlanes
		, const FVector2D& A
		, const FVector2D& B)
	{
		if (IsPointInside(HalfPlanes, A, 0.) || IsPointInside(HalfPlanes, B, 0.))
		{
			return 0.;
		}

		double Best = TNumericLimits<double>::Max();
		for (int32 Index = 0; Index < Vertices.Num() && Best > 0.; ++Index)
		{
			Best = FMath::Min(Best, DistanceSegmentToSegment(A, B, Vertices[Index], Vertices[(Index + 1) % Vertices.Num()]));
		}

		return Best;
	}

	void AppendSegmentBoundaryCrossings(const FVector2D& A
		, const FVector2D& B
		, const TConstArrayView<FVector2D> PolygonVertices
		, FBoundaryCrossings& InOutParameters)
	{
		for (int32 Index = 0; Index < PolygonVertices.Num(); ++Index)
		{
			double ParameterAB = 0.;
			double ParameterCD = 0.;
			if (DoSegmentsIntersect(A, B, PolygonVertices[Index], PolygonVertices[(Index + 1) % PolygonVertices.Num()], ParameterAB, ParameterCD))
			{
				InOutParameters.Add(ParameterAB);
			}
		}
	}

	FBox2D GetArcBounds(const FArc& Arc)
	{
		FBox2D Bounds(ForceInit);
		Bounds += Arc.Start;
		Bounds += Arc.End;
		// The circle's extremes lie on the axes through the center; one wrapped start angle serves the four sweep tests, and a start
		// angle within a turn, as FArcPath::FPrimitiveGeometry and atan2 produce, wraps without the division.
		constexpr int32 NumCircleExtremes = 4;
		constexpr double AxisX[NumCircleExtremes] = { 1., 0., -1., 0. };
		constexpr double AxisY[NumCircleExtremes] = { 0., 1., 0., -1. };
		const double Sweep = FMath::Abs(Arc.SweepAngle);
		const double WrappedStart = FMath::Abs(Arc.StartAngle) < UE_DOUBLE_TWO_PI
			? WrapWithinTurnToTwoPi(Arc.StartAngle)
			: WrapToTwoPi(Arc.StartAngle);
		for (int32 Quarter = 0; Quarter < NumCircleExtremes; ++Quarter)
		{
			const double Angle = Quarter * UE_DOUBLE_HALF_PI;
			const double Difference = Arc.SweepAngle >= 0. ? Angle - WrappedStart : WrappedStart - Angle;
			if (Sweep >= UE_DOUBLE_TWO_PI || WrapWithinTurnToTwoPi(Difference) <= Sweep)
			{
				Bounds += Arc.Center + Arc.Radius * FVector2D(AxisX[Quarter], AxisY[Quarter]);
			}
		}

		return Bounds;
	}

	EBoxPlacement ClassifyBox(const TConstArrayView<FHalfPlane> HalfPlanes, const FBox2D& Box, const double Tolerance)
	{
		const FVector2D Center = Box.GetCenter();
		const FVector2D Extent = Box.GetExtent();
		bool bInside = true;
		for (const FHalfPlane& HalfPlane : HalfPlanes)
		{
			// The box reaches the extent's projection on the normal to either side of its center.
			const double CenterDistance = HalfPlane.SignedDistance(Center);
			const double Spread = FMath::Abs(HalfPlane.Normal.X) * Extent.X + FMath::Abs(HalfPlane.Normal.Y) * Extent.Y;
			if (CenterDistance - Spread > Tolerance)
			{
				return EBoxPlacement::Outside;
			}

			if (CenterDistance + Spread > Tolerance)
			{
				bInside = false;
			}
		}

		return bInside ? EBoxPlacement::Inside : EBoxPlacement::Crossing;
	}

	void AppendSegmentInsideIntervals(const FVector2D& A
		, const FVector2D& B
		, const TConstArrayView<FHalfPlane> HalfPlanes
		, const double Tolerance
		, FParameterIntervals& InOutIntervals)
	{
		// The signed distance is linear along the segment, so each half-plane clips one end of the range (Liang-Barsky).
		double Start = 0.;
		double End = 1.;
		for (const FHalfPlane& HalfPlane : HalfPlanes)
		{
			const double DistanceA = HalfPlane.SignedDistance(A) - Tolerance;
			const double DistanceB = HalfPlane.SignedDistance(B) - Tolerance;
			if (DistanceA > 0. && DistanceB > 0.)
			{
				return;
			}

			if (DistanceA <= 0. && DistanceB <= 0.)
			{
				continue;
			}

			const double Crossing = DistanceA / (DistanceA - DistanceB);
			if (DistanceA > 0.)
			{
				Start = FMath::Max(Start, Crossing);
			}
			else
			{
				End = FMath::Min(End, Crossing);
			}
		}

		if (End >= Start)
		{
			InOutIntervals.Add(FParameterInterval{ Start, End });
		}
	}

	void AppendArcInsideIntervals(const FArc& Arc
		, const TConstArrayView<FHalfPlane> HalfPlanes
		, const double Tolerance
		, FParameterIntervals& InOutIntervals)
	{
		const double Sweep = FMath::Abs(Arc.SweepAngle);
		if (Sweep < SweepEpsilon)
		{
			if (IsPointInside(HalfPlanes, Arc.Start, Tolerance))
			{
				InOutIntervals.Add(FParameterInterval{ 0., 1. });
			}

			return;
		}

		// A negative sweep is mirrored around the start angle, so every interval below runs in the sweep's direction.
		const double Mirror = Arc.SweepAngle >= 0. ? 1. : -1.;
		FParameterPieces Pieces;
		Pieces.Add(FParameterInterval{ 0., 1. });
		for (const FHalfPlane& HalfPlane : HalfPlanes)
		{
			// The circle lies outside the half-plane where Radius cos(Angle - NormalAngle) exceeds this reach.
			const double Reach = HalfPlane.Offset + Tolerance - FVector2D::DotProduct(HalfPlane.Normal, Arc.Center);
			if (Reach >= Arc.Radius)
			{
				continue;
			}

			if (Reach <= -Arc.Radius)
			{
				return;
			}

			const double HalfWidth = FMath::Acos(Reach / Arc.Radius);
			// NormalAngle comes from atan2 and the start angle is wrapped to match it, so one added turn lands their difference in 0 to 2 pi.
			const double Delta = Mirror * (HalfPlane.NormalAngle - WrapToPi(Arc.StartAngle));
			const double ExcludedCenter = Delta < 0. ? Delta + UE_DOUBLE_TWO_PI : Delta;
			// Each turn adds a copy of the excluded interval; the copy a turn before the start and every copy up to the sweep's end can reach it.
			const int32 LastTurn = FMath::CeilToInt32((Sweep + HalfWidth) / UE_DOUBLE_TWO_PI);
			for (int32 Turn = -1; Turn <= LastTurn && !Pieces.IsEmpty(); ++Turn)
			{
				const double Shift = ExcludedCenter + Turn * UE_DOUBLE_TWO_PI;
				const double ExcludedStart = (Shift - HalfWidth) / Sweep;
				const double ExcludedEnd = (Shift + HalfWidth) / Sweep;
				if (ExcludedEnd > 0. && ExcludedStart < 1.)
				{
					RemoveOpenInterval(Pieces, ExcludedStart, ExcludedEnd);
				}
			}

			if (Pieces.IsEmpty())
			{
				return;
			}
		}

		InOutIntervals.Append(Pieces);
	}

	void RemoveOpenInterval(FParameterPieces& InOutPieces, const double Start, const double End)
	{
		for (int32 Index = InOutPieces.Num() - 1; Index >= 0; --Index)
		{
			FParameterInterval& Piece = InOutPieces[Index];
			if (End <= Piece.Start || Start >= Piece.End)
			{
				continue;
			}

			const bool bCutsStart = Start <= Piece.Start;
			const bool bCutsEnd = End >= Piece.End;
			if (bCutsStart && bCutsEnd)
			{
				InOutPieces.RemoveAt(Index);
			}
			else if (bCutsStart)
			{
				Piece.Start = End;
			}
			else if (bCutsEnd)
			{
				Piece.End = Start;
			}
			else
			{
				const double PieceEnd = Piece.End;
				Piece.End = Start;
				InOutPieces.Insert(FParameterInterval{ End, PieceEnd }, Index + 1);
			}
		}
	}

	TOptional<FVector2D> GetEdgeNormalAgainst(const FVector2D& A, const FVector2D& B, const FVector2D& Direction)
	{
		const FVector2D Edge = B - A;
		const double Length = Edge.Size();
		if (Length < UE_DOUBLE_SMALL_NUMBER)
		{
			return TOptional<FVector2D>();
		}

		FVector2D Normal(Edge.Y / Length, -Edge.X / Length);
		if (FVector2D::DotProduct(Normal, Direction) > 0.)
		{
			Normal = -Normal;
		}

		return Normal;
	}
}
