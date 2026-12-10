// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathTestsCommon.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		const FVector2D SampleBox[4] = { FVector2D(0., 0.), FVector2D(10., 0.), FVector2D(10., 4.), FVector2D(0., 4.) };

		/** Slack of the area and interval assertions, and the containment tolerance that admits a corner. */
		constexpr double PlanarRoundingTolerance = 1e-9;

		/** Slack of a value one formula gives: a crossing parameter, the distance between parallels. */
		constexpr double PlanarExactTolerance = 1e-12;

		/** An angle offset past an arc's end that the sweep test takes for rounding. */
		constexpr double PlanarAngleWithinRounding = 1e-10;

		/** An angle offset past an arc's end that the sweep test takes as outside. */
		constexpr double PlanarAngleBeyondRounding = 1e-6;

		/** The random arcs start within this many turns either way of angle zero and sweep within RandomArcSweepSpanInTurns. */
		constexpr double RandomArcStartSpanInTurns = 4.;
		constexpr double RandomArcSweepSpanInTurns = 2.;

		/** Bounds the random arcs' centers to the square from the origin to this on each axis. */
		constexpr double RandomArcCenterExtent = 100.;

		/** Draws the random arcs' radii from RandomArcMinRadius over a span of RandomArcRadiusSpan. */
		constexpr double RandomArcMinRadius = 1.;
		constexpr double RandomArcRadiusSpan = 50.;

		/** Draws an arc over several turns either way, so the angle wrap gets exercised; the sequence is start angle, sweep, center, radius. */
		FArc DrawRandomArc(FDeterministicRandom& InOutRandom)
		{
			const double StartAngle = (InOutRandom.Next() - 0.5) * RandomArcStartSpanInTurns * UE_DOUBLE_TWO_PI;
			const double SweepAngle = (InOutRandom.Next() - 0.5) * RandomArcSweepSpanInTurns * UE_DOUBLE_TWO_PI;
			const FVector2D Center = InOutRandom.NextPoint(FVector2D::ZeroVector, FVector2D(RandomArcCenterExtent, RandomArcCenterExtent));
			return FArc::FromAngles(Center, RandomArcMinRadius + InOutRandom.Next() * RandomArcRadiusSpan, StartAngle, SweepAngle);
		}
	}

	struct FNavDrivablePathTest_PlanarSignedAreaIsPositiveForIncreasingAngleWinding : FAITestBase
	{
		virtual bool InstantTest() override
		{
			AITEST_TRUE("twice the area of a 10 by 4 box", FMath::IsNearlyEqual(Planar::SignedDoubleArea(SampleBox), 80., PlanarRoundingTolerance));

			// A millimeter box a thousand kilometers out, wound clockwise so a lost sign reads as the positive winding: the products of its
			// world coordinates round by about 2, far over its area, while the coordinates round by 1e-8, a hundred-thousandth of the side.
			constexpr double FarAway = 1e8;
			constexpr double TinySide = 1e-3;
			constexpr double FarAreaTolerance = 1e-4 * TinySide * TinySide;
			const FVector2D FarBox[4] = { FVector2D(FarAway, FarAway), FVector2D(FarAway, FarAway + TinySide)
				, FVector2D(FarAway + TinySide, FarAway + TinySide), FVector2D(FarAway + TinySide, FarAway) };
			AITEST_TRUE("a tiny box far from the origin keeps its area"
				, FMath::IsNearlyEqual(Planar::SignedDoubleArea(FarBox), -2. * TinySide * TinySide, FarAreaTolerance));
			Planar::FHalfPlanes FarHalfPlanes;
			Planar::BuildHalfPlanes(FarBox, FarHalfPlanes);
			AITEST_TRUE("and its half-planes hold its center"
				, Planar::IsPointInside(FarHalfPlanes, FVector2D(FarAway + 0.5 * TinySide, FarAway + 0.5 * TinySide), 0.));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarSignedAreaIsPositiveForIncreasingAngleWinding
		, "System.AI.NavDrivablePath.PlanarGeometry.SignedAreaIsPositiveForIncreasingAngleWinding");

	struct FNavDrivablePathTest_PlanarPointInsideAcceptsInteriorAndBoundaryRejectsExterior : FAITestBase
	{
		virtual bool InstantTest() override
		{
			Planar::FHalfPlanes HalfPlanes;
			Planar::BuildHalfPlanes(SampleBox, HalfPlanes);
			AITEST_EQUAL("one half-plane per edge", HalfPlanes.Num(), 4);
			AITEST_TRUE("interior point", Planar::IsPointInside(HalfPlanes, FVector2D(5., 2.), 0.));
			AITEST_TRUE("corner within tolerance", Planar::IsPointInside(HalfPlanes, FVector2D(0., 0.), PlanarRoundingTolerance));
			AITEST_FALSE("point above the top edge", Planar::IsPointInside(HalfPlanes, FVector2D(5., 4.01), 0.));
			AITEST_FALSE("point left of the left edge", Planar::IsPointInside(HalfPlanes, FVector2D(-0.01, 2.), 0.));

			// The reversed winding must produce the same outward half-planes.
			const FVector2D Reversed[4] = { SampleBox[3], SampleBox[2], SampleBox[1], SampleBox[0] };
			Planar::FHalfPlanes ReversedHalfPlanes;
			Planar::BuildHalfPlanes(Reversed, ReversedHalfPlanes);
			AITEST_TRUE("reversed winding keeps the interior inside", Planar::IsPointInside(ReversedHalfPlanes, FVector2D(5., 2.), 0.));
			AITEST_FALSE("reversed winding keeps the exterior outside", Planar::IsPointInside(ReversedHalfPlanes, FVector2D(5., 4.01), 0.));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarPointInsideAcceptsInteriorAndBoundaryRejectsExterior
		, "System.AI.NavDrivablePath.PlanarGeometry.PointInsideAcceptsInteriorAndBoundaryRejectsExterior");

	struct FNavDrivablePathTest_PlanarAngleWithinSweepHandlesWraparoundAndDirection : FAITestBase
	{
		virtual bool InstantTest() override
		{
			AITEST_TRUE("inside a positive sweep", Planar::IsAngleWithinSweep(0.1, -0.2, 0.5));
			AITEST_FALSE("past a positive sweep", Planar::IsAngleWithinSweep(1., -0.2, 0.5));
			AITEST_TRUE("inside a negative sweep", Planar::IsAngleWithinSweep(-0.1, 0.2, -0.5));
			AITEST_TRUE("below the 2 pi wrap", Planar::IsAngleWithinSweep(6.2, 6., 0.5));
			AITEST_TRUE("across the 2 pi wrap", Planar::IsAngleWithinSweep(0.1, 6., 0.5));
			AITEST_FALSE("past the sweep across the 2 pi wrap", Planar::IsAngleWithinSweep(0.3, 6., 0.5));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarAngleWithinSweepHandlesWraparoundAndDirection
		, "System.AI.NavDrivablePath.PlanarGeometry.AngleWithinSweepHandlesWraparoundAndDirection");

	/** Random arcs over several turns and random points on their circles: the point test and the angle test agree, ends included. */
	struct FNavDrivablePathTest_PlanarPointWithinSweepAgreesWithTheAngleTest : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr uint32 Seed = 2026;
			constexpr int32 NumTrials = 5000;
			// Each answer must occur on at least 1 / MinAnswerShareDivisor of the trials.
			constexpr int32 MinAnswerShareDivisor = 10;
			FDeterministicRandom Random(Seed);
			int32 NumDisagreements = 0;
			int32 NumWithin = 0;
			for (int32 Trial = 0; Trial < NumTrials; ++Trial)
			{
				const FArc Arc = DrawRandomArc(Random);
				const double Angle = Random.Next() * UE_DOUBLE_TWO_PI;
				const bool bByAngle = Planar::IsAngleWithinSweep(Angle, Arc.StartAngle, Arc.SweepAngle);
				NumDisagreements += Planar::IsPointWithinSweep(Arc, Arc.GetPointAtAngle(Angle)) != bByAngle ? 1 : 0;
				NumWithin += bByAngle ? 1 : 0;
			}

			AITEST_EQUAL("the point test agrees with the angle test", NumDisagreements, 0);
			AITEST_TRUE("both answers occurred"
				, NumWithin > NumTrials / MinAnswerShareDivisor && NumWithin < NumTrials - NumTrials / MinAnswerShareDivisor);
			const FArc Quarter = FArc::FromAngles(FVector2D::ZeroVector, 2., 0., UE_DOUBLE_HALF_PI);
			AITEST_TRUE("the start counts", Planar::IsPointWithinSweep(Quarter, Quarter.Start));
			AITEST_TRUE("the end counts", Planar::IsPointWithinSweep(Quarter, Quarter.End));
			AITEST_TRUE("a point rounding before the start counts"
				, Planar::IsPointWithinSweep(Quarter, Quarter.GetPointAtAngle(-PlanarAngleWithinRounding)));
			AITEST_FALSE("a point behind the start does not"
				, Planar::IsPointWithinSweep(Quarter, Quarter.GetPointAtAngle(-PlanarAngleBeyondRounding)));
			AITEST_FALSE("a point past the end does not"
				, Planar::IsPointWithinSweep(Quarter, Quarter.GetPointAtAngle(UE_DOUBLE_HALF_PI + PlanarAngleBeyondRounding)));
			const FArc Degenerate = FArc::FromAngles(FVector2D::ZeroVector, 2., 0., 0.);
			AITEST_TRUE("a zero sweep holds its start", Planar::IsPointWithinSweep(Degenerate, Degenerate.Start));
			AITEST_FALSE("a zero sweep excludes the opposite direction"
				, Planar::IsPointWithinSweep(Degenerate, Degenerate.GetPointAtAngle(UE_DOUBLE_PI)));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarPointWithinSweepAgreesWithTheAngleTest
		, "System.AI.NavDrivablePath.PlanarGeometry.PointWithinSweepAgreesWithTheAngleTest");

	/** Random arcs: the box holds every sample of the arc and reaches no farther than the samples allow. */
	struct FNavDrivablePathTest_PlanarArcBoundsMatchTheSampledArc : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr uint32 Seed = 7;
			constexpr int32 NumTrials = 500;
			constexpr int32 NumSamples = 2000;
			constexpr double BoundsTolerance = 1e-9;
			FDeterministicRandom Random(Seed);
			for (int32 Trial = 0; Trial < NumTrials; ++Trial)
			{
				const FArc Arc = DrawRandomArc(Random);
				const FBox2D Bounds = Planar::GetArcBounds(Arc);
				FBox2D Sampled(ForceInit);
				for (int32 Sample = 0; Sample <= NumSamples; ++Sample)
				{
					Sampled += Arc.GetPointAtAngle(Arc.StartAngle + Arc.SweepAngle * Sample / NumSamples);
				}

				// An extreme lies within half a sample step of a sample, so the samples fall short of it by at most the sagitta of that step.
				const double Slack = Arc.Radius * (1. - FMath::Cos(0.5 * FMath::Abs(Arc.SweepAngle) / NumSamples)) + BoundsTolerance;
				const bool bHoldsSamples = Bounds.Min.X <= Sampled.Min.X + BoundsTolerance && Bounds.Min.Y <= Sampled.Min.Y + BoundsTolerance
					&& Bounds.Max.X >= Sampled.Max.X - BoundsTolerance && Bounds.Max.Y >= Sampled.Max.Y - BoundsTolerance;
				const bool bWithinSamples = Bounds.Min.X >= Sampled.Min.X - Slack && Bounds.Min.Y >= Sampled.Min.Y - Slack
					&& Bounds.Max.X <= Sampled.Max.X + Slack && Bounds.Max.Y <= Sampled.Max.Y + Slack;
				AITEST_TRUE("the box holds every sample of the arc", bHoldsSamples);
				AITEST_TRUE("the box reaches no farther than the samples allow", bWithinSamples);
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarArcBoundsMatchTheSampledArc
		, "System.AI.NavDrivablePath.PlanarGeometry.ArcBoundsMatchTheSampledArc");

	struct FNavDrivablePathTest_PlanarIntersectSegmentsFindsTheCrossing : FAITestBase
	{
		virtual bool InstantTest() override
		{
			double T = 0.;
			double U = 0.;
			AITEST_TRUE("diagonals cross"
				, Planar::DoSegmentsIntersect(FVector2D(0., 0.), FVector2D(4., 4.), FVector2D(0., 4.), FVector2D(4., 0.), T, U));
			AITEST_TRUE("crossing is at the center"
				, FMath::IsNearlyEqual(T, 0.5, PlanarExactTolerance) && FMath::IsNearlyEqual(U, 0.5, PlanarExactTolerance));
			AITEST_FALSE("parallel segments do not cross"
				, Planar::DoSegmentsIntersect(FVector2D(0., 0.), FVector2D(1., 0.), FVector2D(0., 1.), FVector2D(1., 1.), T, U));
			AITEST_TRUE("crossing segments are at distance zero"
				, FMath::IsNearlyZero(Planar::DistanceSegmentToSegment(FVector2D(0., 0.), FVector2D(4., 4.), FVector2D(0., 4.), FVector2D(4., 0.))));
			const double ParallelDistance = Planar::DistanceSegmentToSegment(FVector2D(0., 0.), FVector2D(1., 0.)
				, FVector2D(0., 1.), FVector2D(1., 1.));
			AITEST_TRUE("parallel segments one unit apart", FMath::IsNearlyEqual(ParallelDistance, 1., PlanarExactTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarIntersectSegmentsFindsTheCrossing
		, "System.AI.NavDrivablePath.PlanarGeometry.IntersectSegmentsFindsTheCrossing");

	struct FNavDrivablePathTest_PlanarInsideIntervalsClipSegmentsAndArcsToTheBox : FAITestBase
	{
		virtual bool InstantTest() override
		{
			Planar::FHalfPlanes HalfPlanes;
			Planar::BuildHalfPlanes(SampleBox, HalfPlanes);
			Planar::FParameterIntervals Intervals;
			Planar::AppendSegmentInsideIntervals(FVector2D(-10., 2.), FVector2D(30., 2.), HalfPlanes, 0., Intervals);
			AITEST_EQUAL("a segment through the box gives one interval", Intervals.Num(), 1);
			AITEST_TRUE("the interval is the quarter to the half of the segment"
				, FMath::IsNearlyEqual(Intervals[0].Start, 0.25, PlanarRoundingTolerance)
					&& FMath::IsNearlyEqual(Intervals[0].End, 0.5, PlanarRoundingTolerance));

			Intervals.Reset();
			Planar::AppendSegmentInsideIntervals(FVector2D(2., 2.), FVector2D(8., 3.), HalfPlanes, 0., Intervals);
			AITEST_TRUE("a segment inside keeps its whole range", Intervals.Num() == 1 && Intervals[0].Start == 0. && Intervals[0].End == 1.);

			Intervals.Reset();
			Planar::AppendSegmentInsideIntervals(FVector2D(2., 6.), FVector2D(8., 6.), HalfPlanes, 0., Intervals);
			AITEST_EQUAL("a segment outside gives nothing", Intervals.Num(), 0);

			// Sweeps a half circle of radius 1.5 around (10, 2) from angle 0, which enters the box at angle pi / 2, halfway along its sweep.
			Intervals.Reset();
			Planar::AppendArcInsideIntervals(FArc::FromAngles(FVector2D(10., 2.), 1.5, 0., UE_DOUBLE_PI), HalfPlanes, 0., Intervals);
			AITEST_EQUAL("an arc entering the box gives one interval", Intervals.Num(), 1);
			AITEST_TRUE("the arc is inside from its midpoint on"
				, FMath::IsNearlyEqual(Intervals[0].Start, 0.5, PlanarRoundingTolerance)
					&& FMath::IsNearlyEqual(Intervals[0].End, 1., PlanarRoundingTolerance));

			Intervals.Reset();
			Planar::AppendArcInsideIntervals(FArc::FromAngles(FVector2D(10., 2.), 1.5, UE_DOUBLE_PI, -UE_DOUBLE_PI), HalfPlanes, 0., Intervals);
			AITEST_TRUE("the same arc swept backwards is inside until its midpoint"
				, Intervals.Num() == 1 && FMath::IsNearlyEqual(Intervals[0].Start, 0., PlanarRoundingTolerance)
					&& FMath::IsNearlyEqual(Intervals[0].End, 0.5, PlanarRoundingTolerance));

			// A full circle of radius 1 around (10, 2) started inside the box at angle pi is inside on its first and last quarters.
			Intervals.Reset();
			Planar::AppendArcInsideIntervals(FArc::FromAngles(FVector2D(10., 2.), 1., UE_DOUBLE_PI, UE_DOUBLE_TWO_PI), HalfPlanes, 0., Intervals);
			AITEST_EQUAL("a full circle on the edge is inside on two pieces", Intervals.Num(), 2);
			AITEST_TRUE("the pieces are the first and the last quarter"
				, FMath::IsNearlyEqual(Intervals[0].End, 0.25, PlanarRoundingTolerance)
					&& FMath::IsNearlyEqual(Intervals[1].Start, 0.75, PlanarRoundingTolerance));

			Intervals.Reset();
			Planar::AppendArcInsideIntervals(FArc::FromAngles(FVector2D(5., 2.), 1., 0., UE_DOUBLE_TWO_PI), HalfPlanes, 0., Intervals);
			AITEST_TRUE("a circle inside keeps its whole range", Intervals.Num() == 1 && Intervals[0].Start == 0. && Intervals[0].End == 1.);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarInsideIntervalsClipSegmentsAndArcsToTheBox
		, "System.AI.NavDrivablePath.PlanarGeometry.InsideIntervalsClipSegmentsAndArcsToTheBox");

	struct FNavDrivablePathTest_PlanarIntervalsCoverTheUnitIntervalOnlyWithoutGaps : FAITestBase
	{
		virtual bool InstantTest() override
		{
			Planar::FParameterIntervals Intervals;
			AITEST_FALSE("nothing covers nothing", DoIntervalsCoverUnitInterval(Intervals));
			Intervals = { { 0.6, 1. }, { 0., 0.3 }, { 0.3, 0.6 } };
			AITEST_TRUE("touching intervals in any order cover the range", DoIntervalsCoverUnitInterval(Intervals));
			Intervals = { { 0., 0.4 }, { 0.6, 1. } };
			AITEST_FALSE("a gap in the middle fails", DoIntervalsCoverUnitInterval(Intervals));
			Intervals = { { 0.1, 1. } };
			AITEST_FALSE("a gap at the start fails", DoIntervalsCoverUnitInterval(Intervals));
			Intervals = { { 0., 0.9 } };
			AITEST_FALSE("a gap at the end fails", DoIntervalsCoverUnitInterval(Intervals));
			Intervals = { { 0., 0.5 }, { 0.5 + 0.5 * Planar::CoverageEpsilon, 1. } };
			AITEST_TRUE("a gap below the epsilon is rounding", DoIntervalsCoverUnitInterval(Intervals));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PlanarIntervalsCoverTheUnitIntervalOnlyWithoutGaps
		, "System.AI.NavDrivablePath.PlanarGeometry.IntervalsCoverTheUnitIntervalOnlyWithoutGaps");
}
