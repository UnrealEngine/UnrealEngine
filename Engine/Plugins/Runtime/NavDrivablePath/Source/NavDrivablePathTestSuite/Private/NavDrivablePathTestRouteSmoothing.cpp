// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestRouteSmoothing.h"
#include "Containers/Array.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathStationLattice.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** A route vertex turning by less than this (2 degrees) is not a corner and is not pushed out of its obstacle. */
		constexpr double MinCornerTurnInRadians = 0.035;

		/** Clearance a shifted corner keeps from the free distance its probe found, as a fraction of the target radius. */
		constexpr double VertexMarginInRadii = 0.01;

		constexpr double SampleSpacingInRadii = 0.25;
		/** No point moves farther than this per iteration, in sample spacings, whatever the gradient says. */
		constexpr double MaxMoveInSpacings = 0.5;

		/** Chord tolerance of the tessellation MeasureArcPathQuality measures the distance from the route on, in radii. */
		constexpr double RouteDistanceChordToleranceInRadii = 0.01;

		/** Spacing MeasureArcPathQuality samples a straight's interior at, in radii; Tessellate emits a straight's end alone. */
		constexpr double RouteDistanceStraightSampleSpacingInRadii = 0.1;

		/** A chord shorter than this joins two coincident points and adds no primitive. */
		constexpr double DegenerateChordLength = 1e-9;

		/** A triple whose sine squared is under this is collinear or folded, and its curvature has no gradient. */
		constexpr double CollinearSineSquared = 1e-12;

		/** A resampled polyline keeps at least this many steps, so its ends are never its only points. */
		constexpr int32 MinResampleSteps = 2;

		/** Location and heading slack within which the fitted chain's end counts as the goal state. */
		constexpr double GoalStateTolerance = 1e-6;

		double HeadingOf(const FVector2D& Direction)
		{
			return FMath::Atan2(Direction.Y, Direction.X);
		}

		EArcPathPrimitive TurnTypeOfSign(const double Sign)
		{
			return Sign > 0. ? EArcPathPrimitive::TurnRight : EArcPathPrimitive::TurnLeft;
		}

		void AppendStraight(FArcPath& InOutPath, const double Length)
		{
			if (Length > DegenerateChordLength)
			{
				InOutPath.Primitives.Add(FArcPath::FPrimitive{ EArcPathPrimitive::Straight, Length, 0. });
			}
		}

		/** Holds a route vertex the path turns around. */
		struct FCorner
		{
			/** Index of the vertex in the route CollectCorners read. */
			int32 RouteVertex = INDEX_NONE;
			FVector2D Vertex = FVector2D::ZeroVector;
			/** Unit bisector pointing into the turn. */
			FVector2D InwardBisector = FVector2D::ZeroVector;
			double TurnAngle = 0.;
		};

		/** Collects the corners of the route in route order; collinear vertices and degenerate legs make none. */
		void CollectCorners(const TConstArrayView<FVector2D> Route, TArray<FCorner>& OutCorners)
		{
			OutCorners.Reset();
			const FRouteGeometry Geometry(Route);
			for (int32 Vertex = 1; Vertex + 1 < Route.Num(); ++Vertex)
			{
				// GetSignedTurn is zero at a degenerate leg, which the turn threshold then skips with the collinear vertices.
				const double Turn = Geometry.GetSignedTurn(Vertex);
				if (FMath::Abs(Turn) < MinCornerTurnInRadians)
				{
					continue;
				}

				FCorner& Corner = OutCorners.AddDefaulted_GetRef();
				Corner.RouteVertex = Vertex;
				Corner.Vertex = Route[Vertex];
				Corner.InwardBisector = (Geometry.Directions[Vertex] - Geometry.Directions[Vertex - 1]).GetSafeNormal();
				Corner.TurnAngle = FMath::Abs(Turn);
			}
		}

		/**
		 * Appends the arc, or straight, from State to End and writes the end state, whose heading follows from the geometry. An end
		 * behind the start comes out as an arc sweeping past a half turn; returns false for one on the heading line, which no arc reaches.
		 */
		bool TryAppendArcThroughPoint(FArcPath& InOutPath, const FDirectedLocation2D& State, const FVector2D& End, FDirectedLocation2D& OutEnd)
		{
			const FVector2D Chord = End - State.Location;
			const double ChordLength = Chord.Size();
			OutEnd = State;
			if (ChordLength <= DegenerateChordLength)
			{
				return true;
			}

			const double Cross = FVector2D::CrossProduct(State.GetDirection(), Chord);
			const double Dot = FVector2D::DotProduct(State.GetDirection(), Chord);
			if (FMath::Abs(Cross) <= DegenerateChordLength * ChordLength)
			{
				if (Dot <= 0.)
				{
					return false;
				}

				AppendStraight(InOutPath, ChordLength);
				OutEnd = State.MovedForward(ChordLength);
				return true;
			}

			// The arc's center lies on the normal at the start; the chord subtends twice the angle between the heading and the chord.
			const double Radius = ChordLength * ChordLength / (2. * FMath::Abs(Cross));
			const double Sweep = 2. * FMath::Atan2(FMath::Abs(Cross), Dot);
			const double Sign = Cross > 0. ? 1. : -1.;
			const FArcPath::FPrimitive Primitive{ TurnTypeOfSign(Sign), Sweep * Radius, Radius };
			InOutPath.Primitives.Add(Primitive);
			OutEnd = FArcPath::Advance(State, Primitive);
			return true;
		}
	}

	bool TryAppendBiarc(FArcPath& InOutPath, const FDirectedLocation2D& State, const FDirectedLocation2D& To, FDirectedLocation2D& OutEnd)
	{
		const FVector2D Chord = To.Location - State.Location;
		if (Chord.Size() <= DegenerateChordLength)
		{
			// Coincident points leave no chord to bend around, so only To's own heading is reached, with nothing appended.
			OutEnd = State;
			return State.Equals(To, DegenerateChordLength, GoalStateTolerance);
		}

		const FVector2D& T0 = State.GetDirection();
		const FVector2D& T1 = To.GetDirection();
		const double A = 2. * (1. - FVector2D::DotProduct(T0, T1));
		const double ChordAlongTangents = FVector2D::DotProduct(Chord, T0 + T1);
		const double ChordLengthSquared = Chord.SizeSquared();
		const double Root = FMath::Sqrt(ChordAlongTangents * ChordAlongTangents + A * ChordLengthSquared);
		// Solves A D^2 + 2 (Chord . (T0 + T1)) D - |Chord|^2 = 0 for its positive root in the form whose subtraction cannot cancel: the
		// quotient form for a chord ahead of the tangents, exact down to parallel ones, and the difference form for a chord behind them,
		// where parallel tangents have no finite root.
		double D = 0.;
		if (ChordAlongTangents >= 0.)
		{
			// Both terms vanish only for parallel tangents across the chord, where the control points cancel whatever D is.
			D = ChordAlongTangents + Root > 0. ? ChordLengthSquared / (ChordAlongTangents + Root) : 0.;
		}
		else if (A > UE_DOUBLE_SMALL_NUMBER)
		{
			D = (Root - ChordAlongTangents) / A;
		}

		// With D at 0 the join is the chord's midpoint; across parallel tangents the biarc is then two half turns.
		const FVector2D Join = 0.5 * (State.Location + D * T0 + To.Location - D * T1);
		FDirectedLocation2D AtJoin;
		if (!TryAppendArcThroughPoint(InOutPath, State, Join, AtJoin) || !TryAppendArcThroughPoint(InOutPath, AtJoin, To.Location, OutEnd))
		{
			return false;
		}

		// A join on To leaves the second arc no chord to turn through, so the first arc's heading stands and may miss To's.
		return OutEnd.Equals(To, GoalStateTolerance, GoalStateTolerance);
	}

	namespace
	{
		/**
		 * Copies the route with each corner vertex moved out of its obstacle along the outward bisector, far enough that a fillet of
		 * the target radius at the moved vertex passes the original one at the vertex margin, capped by the free distance that way.
		 */
		void ShiftCornersOutward(const FSmoothingInput& Input, TArray<FVector2D>& OutRoute)
		{
			OutRoute.Reset(Input.Route.Num());
			OutRoute.Append(Input.Route.GetData(), Input.Route.Num());
			const double VertexMargin = VertexMarginInRadii * Input.MinTurnRadius;
			TArray<FCorner> Corners;
			CollectCorners(Input.Route, Corners);
			for (const FCorner& Corner : Corners)
			{
				// A fillet of radius R at a corner of turn A has its midpoint R (sec(A / 2) - 1) from the vertex along the bisector.
				const double Wanted = Input.MinTurnRadius * (1. / FMath::Cos(0.5 * Corner.TurnAngle) - 1.) + VertexMargin;
				const FVector2D Outward = -Corner.InwardBisector;
				const double Free = Input.FreeSpace.Probe(Corner.Vertex, Outward, Wanted + VertexMargin).Distance;
				OutRoute[Corner.RouteVertex] = Corner.Vertex + FMath::Max(0., FMath::Min(Wanted, Free - VertexMargin)) * Outward;
			}
		}

		/** Resamples the polyline at equal arc-length steps of about Spacing, its ends kept. */
		void Resample(const TConstArrayView<FVector2D> Polyline, const double Spacing, TArray<FVector2D>& OutPoints)
		{
			OutPoints.Reset();
			double Length = 0.;
			for (int32 Index = 1; Index < Polyline.Num(); ++Index)
			{
				Length += FVector2D::Distance(Polyline[Index - 1], Polyline[Index]);
			}

			const int32 NumSteps = FMath::Max(MinResampleSteps, FMath::CeilToInt32(Length / Spacing));
			const double Step = Length / NumSteps;
			OutPoints.Reserve(NumSteps + 1);
			OutPoints.Add(Polyline[0]);
			int32 Segment = 0;
			double SegmentStart = 0.;
			double SegmentLength = FVector2D::Distance(Polyline[0], Polyline[1]);
			for (int32 Sample = 1; Sample < NumSteps; ++Sample)
			{
				const double Target = Sample * Step;
				while (Segment + 2 < Polyline.Num() && SegmentStart + SegmentLength < Target)
				{
					SegmentStart += SegmentLength;
					++Segment;
					SegmentLength = FVector2D::Distance(Polyline[Segment], Polyline[Segment + 1]);
				}

				const double Alpha = SegmentLength > DegenerateChordLength ? FMath::Clamp((Target - SegmentStart) / SegmentLength, 0., 1.) : 0.;
				OutPoints.Add(FMath::Lerp(Polyline[Segment], Polyline[Segment + 1], Alpha));
			}

			OutPoints.Add(Polyline.Last());
		}

		/** Holds the curvature penalty (Curvature - MaxCurvature)^2 and the descent step taken against it. */
		struct FCurvaturePenalty
		{
			double MaxCurvature = 0.;
			double Step = 0.;
		};

		/** Holds the moves of three consecutive samples, which the curvature descent adds to. */
		struct FTripleMoves
		{
			FVector2D& Previous;
			FVector2D& Point;
			FVector2D& Next;
		};

		/**
		 * Adds to the moves the descent step of the penalty at the middle of three points, where the curvature is the heading change over
		 * the first leg's length; nothing below Penalty.MaxCurvature or at a collinear or folded triple.
		 */
		void AccumulateCurvatureDescent(const FVector2D& Previous
			, const FVector2D& Point
			, const FVector2D& Next
			, const FCurvaturePenalty& Penalty
			, const FTripleMoves& InOutMoves)
		{
			const FVector2D A = Point - Previous;
			const FVector2D B = Next - Point;
			const double LengthA = A.Size();
			const double LengthB = B.Size();
			if (LengthA <= DegenerateChordLength || LengthB <= DegenerateChordLength)
			{
				return;
			}

			const double Cosine = FMath::Clamp(FVector2D::DotProduct(A, B) / (LengthA * LengthB), -1., 1.);
			const double SineSquared = 1. - Cosine * Cosine;
			if (SineSquared < CollinearSineSquared)
			{
				return;
			}

			const double HeadingChange = FMath::Acos(Cosine);
			const double Curvature = HeadingChange / LengthA;
			if (Curvature <= Penalty.MaxCurvature)
			{
				return;
			}

			// d acos / d cos, then d cos / dA and d cos / dB, then the quotient rule on the leg length.
			const double HeadingChangePerCosine = -1. / FMath::Sqrt(SineSquared);
			const FVector2D UnitA = A / LengthA;
			const FVector2D UnitB = B / LengthB;
			const FVector2D CosinePerA = (UnitB - Cosine * UnitA) / LengthA;
			const FVector2D CosinePerB = (UnitA - Cosine * UnitB) / LengthB;
			const FVector2D CurvaturePerA = (HeadingChangePerCosine / LengthA) * CosinePerA - (HeadingChange / (LengthA * LengthA)) * UnitA;
			const FVector2D CurvaturePerB = (HeadingChangePerCosine / LengthA) * CosinePerB;
			const double Scale = -Penalty.Step * 2. * (Curvature - Penalty.MaxCurvature);
			InOutMoves.Previous += Scale * -CurvaturePerA;
			InOutMoves.Point += Scale * (CurvaturePerA - CurvaturePerB);
			InOutMoves.Next += Scale * CurvaturePerB;
		}

		/**
		 * Relaxes the interior points for Settings.NumGradientIterations steps: each adds Settings.LaplacianStep of the Laplacian and
		 * the curvature descent of every triple, the ends and one ghost point beyond each, placed along the end headings, held fixed. A
		 * point whose step would leave the free space stays.
		 */
		void RelaxSamples(const FSmoothingInput& Input, const double Spacing, const FBiarcChainSettings& Settings, TArray<FVector2D>& InOutPoints)
		{
			const int32 Num = InOutPoints.Num();
			const FVector2D GhostBefore = Input.Start.Location - Spacing * Input.Start.GetDirection();
			const FVector2D GhostAfter = Input.Goal.Location + Spacing * Input.Goal.GetDirection();
			const FCurvaturePenalty Penalty{ 1. / Input.MinTurnRadius, Settings.CurvatureStepInSpacings * Spacing * Spacing * Spacing * Spacing };
			const double MaxMove = MaxMoveInSpacings * Spacing;
			TArray<FVector2D> Moves;
			Moves.SetNumZeroed(Num);
			for (int32 Iteration = 0; Iteration < Settings.NumGradientIterations; ++Iteration)
			{
				for (FVector2D& Move : Moves)
				{
					Move = FVector2D::ZeroVector;
				}

				for (int32 Index = 1; Index + 1 < Num; ++Index)
				{
					Moves[Index] += Settings.LaplacianStep * (InOutPoints[Index - 1] + InOutPoints[Index + 1] - 2. * InOutPoints[Index]);
				}

				FVector2D GhostMove = FVector2D::ZeroVector;
				AccumulateCurvatureDescent(GhostBefore, InOutPoints[0], InOutPoints[1], Penalty, FTripleMoves{ GhostMove, Moves[0], Moves[1] });
				for (int32 Index = 1; Index + 1 < Num; ++Index)
				{
					AccumulateCurvatureDescent(InOutPoints[Index - 1], InOutPoints[Index], InOutPoints[Index + 1], Penalty
						, FTripleMoves{ Moves[Index - 1], Moves[Index], Moves[Index + 1] });
				}

				AccumulateCurvatureDescent(InOutPoints[Num - 2], InOutPoints[Num - 1], GhostAfter, Penalty
					, FTripleMoves{ Moves[Num - 2], Moves[Num - 1], GhostMove });
				for (int32 Index = 1; Index + 1 < Num; ++Index)
				{
					const FVector2D Moved = InOutPoints[Index] + Moves[Index].GetClampedToMaxSize(MaxMove);
					if (Input.FreeSpace.Contains(Moved))
					{
						InOutPoints[Index] = Moved;
					}
				}
			}
		}

		/**
		 * Fits the biarc chain from the start state through every KnotStride-th point, tangents over half a stride each way, to the goal
		 * state; false when a biarc fails to reach its knot or the goal state (TryAppendBiarc), OutPath then holding the primitives fitted so far.
		 */
		bool TryFitBiarcChain(const FSmoothingInput& Input, const TConstArrayView<FVector2D> Points, const int32 KnotStride, FArcPath& OutPath)
		{
			OutPath = FArcPath();
			OutPath.Start = Input.Start;
			FDirectedLocation2D State = Input.Start;
			const int32 HalfWindow = FMath::Max(1, KnotStride / 2);
			for (int32 Index = KnotStride; Index + 1 < Points.Num(); Index += KnotStride)
			{
				const FVector2D Before = Points[FMath::Max(0, Index - HalfWindow)];
				const FVector2D After = Points[FMath::Min(Points.Num() - 1, Index + HalfWindow)];
				const FVector2D Tangent = (After - Before).GetSafeNormal();
				if (Tangent.IsZero())
				{
					continue;
				}

				FDirectedLocation2D AtKnot;
				if (!TryAppendBiarc(OutPath, State, FDirectedLocation2D(Points[Index], HeadingOf(Tangent), Tangent), AtKnot))
				{
					return false;
				}

				State = AtKnot;
			}

			FDirectedLocation2D AtGoal;
			return TryAppendBiarc(OutPath, State, Input.Goal, AtGoal);
		}

		ESmoothingResult JudgeContainment(const FSmoothingInput& Input, const FArcPath& Path)
		{
			return Input.FreeSpace.IsArcPathInside(Path) ? ESmoothingResult::Smoothed : ESmoothingResult::LeftFreeSpace;
		}
	}

	ESmoothingResult SmoothWithBiarcChain(const FSmoothingInput& Input, const FBiarcChainSettings& Settings, FArcPath& OutPath)
	{
		if (Input.Route.Num() < 2)
		{
			return ESmoothingResult::NoGeometry;
		}

		TArray<FVector2D> Shifted;
		ShiftCornersOutward(Input, Shifted);
		TArray<FVector2D> Points;
		const double Spacing = SampleSpacingInRadii * Input.MinTurnRadius;
		Resample(Shifted, Spacing, Points);
		RelaxSamples(Input, Spacing, Settings, Points);
		if (!TryFitBiarcChain(Input, Points, FMath::Max(1, Settings.KnotStride), OutPath))
		{
			return ESmoothingResult::NoGeometry;
		}

		return JudgeContainment(Input, OutPath);
	}

	FArcPathQuality MeasureArcPathQuality(const FArcPath& Path, const TConstArrayView<FVector2D> Route, const double MinTurnRadius)
	{
		FArcPathQuality Quality;
		Quality.Length = Path.GetLength();
		Quality.NumPrimitives = Path.Primitives.Num();
		double LengthUnderRadius = 0.;
		EArcPathPrimitive LastTurn = EArcPathPrimitive::Straight;
		for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
		{
			if (Primitive.Type == EArcPathPrimitive::Straight)
			{
				continue;
			}

			Quality.MinArcRadius = FMath::Min(Quality.MinArcRadius, Primitive.Radius);
			if (Primitive.Radius < MinTurnRadius * (1. - UE_DOUBLE_KINDA_SMALL_NUMBER))
			{
				LengthUnderRadius += Primitive.Length;
			}

			if (LastTurn != EArcPathPrimitive::Straight && LastTurn != Primitive.Type)
			{
				++Quality.NumTurnSignChanges;
			}

			LastTurn = Primitive.Type;
		}

		Quality.FractionOfLengthBelowMinTurnRadius = Quality.Length > 0. ? LengthUnderRadius / Quality.Length : 0.;
		const auto DistanceToRoute = [Route](const FVector2D& Point)
		{
			if (Route.Num() == 1)
			{
				return FVector2D::Distance(Point, Route[0]);
			}

			double Nearest = TNumericLimits<double>::Max();
			for (int32 Index = 1; Index < Route.Num(); ++Index)
			{
				Nearest = FMath::Min(Nearest, Planar::DistancePointToSegment(Point, Route[Index - 1], Route[Index]));
			}

			return Nearest;
		};

		TArray<FVector2D> Points;
		TArray<int32> PrimitiveIndices;
		Path.Tessellate(RouteDistanceChordToleranceInRadii * MinTurnRadius, Points, PrimitiveIndices);
		const double StraightSampleSpacing = RouteDistanceStraightSampleSpacingInRadii * MinTurnRadius;
		for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
		{
			Quality.MaxDistanceFromRoute = FMath::Max(Quality.MaxDistanceFromRoute, DistanceToRoute(Points[PointIndex]));
			// A straight can leave the route between its ends, which are the only points Tessellate emits for it.
			const bool bNextIsAStraight = PointIndex + 1 < Points.Num()
				&& Path.Primitives[PrimitiveIndices[PointIndex + 1]].Type == EArcPathPrimitive::Straight;
			if (bNextIsAStraight && StraightSampleSpacing > 0.)
			{
				const FVector2D& From = Points[PointIndex];
				const FVector2D& To = Points[PointIndex + 1];
				const int32 NumSteps = FMath::CeilToInt32(FVector2D::Distance(From, To) / StraightSampleSpacing);
				for (int32 Step = 1; Step < NumSteps; ++Step)
				{
					const FVector2D Sample = FMath::Lerp(From, To, static_cast<double>(Step) / NumSteps);
					Quality.MaxDistanceFromRoute = FMath::Max(Quality.MaxDistanceFromRoute, DistanceToRoute(Sample));
				}
			}
		}

		return Quality;
	}
}
