// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathDubins.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathTestsCommon.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Random pairs each sweep solves. */
		constexpr int32 NumSweepPairs = 2000;

		/** Words a sweep must have checked, so a word set that came out empty would fail it. */
		constexpr int32 MinWordsChecked = 4000;

		/** The sweeps draw their states from the square this far from the origin on each axis. */
		constexpr double DubinsSampleHalfExtent = 20.;

		/** The sweeps draw their radius from DubinsMinSampleRadius over a span of DubinsSampleRadiusSpan. */
		constexpr double DubinsMinSampleRadius = 1.;
		constexpr double DubinsSampleRadiusSpan = 4.;

		/** Slack where only the rounding of a sum intervenes: lengths and the start state a path copies. */
		constexpr double DubinsFineTolerance = 1e-9;

		/** Slack of a state reached through several primitives, and of a length compared across words. */
		constexpr double DubinsCoarseTolerance = 1e-6;

		/** Containment tolerance of the boxes the fallback test builds. */
		constexpr double DubinsBoxContainmentTolerance = 1e-9;

		/** Chord tolerance of the tessellation test. */
		constexpr double DubinsChordTolerance = 0.01;

		/** Share of the arc length the polyline at DubinsChordTolerance keeps at least. */
		constexpr double DubinsMinChordLengthFraction = 0.99;

		FDirectedLocation2D DrawSampleState(FDeterministicRandom& InOutRandom)
		{
			return InOutRandom.NextDirectedLocation(FVector2D(-DubinsSampleHalfExtent, -DubinsSampleHalfExtent)
				, FVector2D(DubinsSampleHalfExtent, DubinsSampleHalfExtent));
		}

		double DrawSampleRadius(FDeterministicRandom& InOutRandom)
		{
			return DubinsMinSampleRadius + InOutRandom.Next() * DubinsSampleRadiusSpan;
		}
	}

	struct FNavDrivablePathTest_DubinsEveryWordEndsAtTheRequestedState : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr uint32 Seed = 42;
			FDeterministicRandom Random(Seed);
			int32 NumChecked = 0;
			TArray<FArcPath, TInlineAllocator<Dubins::MaxWords>> Words;
			for (int32 Pair = 0; Pair < NumSweepPairs; ++Pair)
			{
				const FDirectedLocation2D From = DrawSampleState(Random);
				const FDirectedLocation2D To = DrawSampleState(Random);
				const double Radius = DrawSampleRadius(Random);
				SolveAllWords(From, To, Radius, Words);
				for (const FArcPath& Word : Words)
				{
					AITEST_TRUE("word ends at the requested state", Word.GetEnd().Equals(To, DubinsCoarseTolerance, DubinsCoarseTolerance));
					AITEST_TRUE("word is at least as long as the chord"
						, Word.GetLength() >= FVector2D::Distance(From.Location, To.Location) - DubinsFineTolerance);
					++NumChecked;
				}
			}

			AITEST_TRUE("enough words existed to mean anything", NumChecked > MinWordsChecked);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_DubinsEveryWordEndsAtTheRequestedState
		, "System.AI.NavDrivablePath.Dubins.EveryWordEndsAtTheRequestedState");

	/** The set's lengths are the built paths' lengths, the words come shortest first, and every built word ends at To. */
	struct FNavDrivablePathTest_DubinsWordSetLengthsMatchTheBuiltPaths : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr uint32 Seed = 5;
			FDeterministicRandom Random(Seed);
			int32 NumChecked = 0;
			FArcPath Path;
			for (int32 Pair = 0; Pair < NumSweepPairs; ++Pair)
			{
				const double Radius = DrawSampleRadius(Random);
				// Pairs up to a few radii apart, so the arc-middle words, which exist only when the centers lie within four radii, occur often.
				const double Reach = Radius * (Random.Next() < 0.5 ? 3. : 12.);
				const FDirectedLocation2D From = DrawSampleState(Random);
				const FVector2D Offset = Random.NextPoint(FVector2D(-1., -1.), FVector2D(1., 1.));
				const FDirectedLocation2D To(From.Location + Offset * Reach, Random.Next() * UE_DOUBLE_TWO_PI);
				const Dubins::FWordSet Words(From, To, Radius);
				AITEST_TRUE("the set keeps its pair", Words.GetFrom().Equals(From, 0., 0.) && Words.GetTo().Equals(To, 0., 0.));
				for (int32 Index = 0; Index < Words.NumWords(); ++Index)
				{
					Words.BuildPath(Index, Path);
					AITEST_TRUE("the set's length is the built path's within the planner's cost epsilon"
						, FMath::IsNearlyEqual(Words.GetLength(Index), Path.GetLength(), DubinsFineTolerance));
					AITEST_TRUE("the words come shortest first", Index == 0 || Words.GetLength(Index - 1) <= Words.GetLength(Index));
					AITEST_TRUE("the built word ends at To", Path.GetEnd().Equals(To, DubinsCoarseTolerance, DubinsCoarseTolerance));
					++NumChecked;
				}
			}

			AITEST_TRUE("enough words existed to mean anything", NumChecked > MinWordsChecked);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_DubinsWordSetLengthsMatchTheBuiltPaths
		, "System.AI.NavDrivablePath.Dubins.WordSetLengthsMatchTheBuiltPaths");

	struct FNavDrivablePathTest_DubinsStraightAheadIsAPureStraight : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FArcPath Path;
			AITEST_TRUE("a word exists"
				, TrySolveShortestPath(FDirectedLocation2D(FVector2D(0., 0.), 0.), FDirectedLocation2D(FVector2D(10., 0.), 0.), 2., Path));
			AITEST_TRUE("length equals the distance", FMath::IsNearlyEqual(Path.GetLength(), 10., DubinsFineTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_DubinsStraightAheadIsAPureStraight
		, "System.AI.NavDrivablePath.Dubins.StraightAheadIsAPureStraight");

	struct FNavDrivablePathTest_DubinsUTurnIntoALaneTwoRadiiAwayIsAHalfCircle : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const double Radius = 3.;
			FArcPath Path;
			const FDirectedLocation2D From(FVector2D(0., 0.), 0.);
			const FDirectedLocation2D To(FVector2D(0., 2. * Radius), UE_DOUBLE_PI);
			AITEST_TRUE("a word exists", TrySolveShortestPath(From, To, Radius, Path));
			AITEST_TRUE("length is half a circle", FMath::IsNearlyEqual(Path.GetLength(), UE_DOUBLE_PI * Radius, DubinsCoarseTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_DubinsUTurnIntoALaneTwoRadiiAwayIsAHalfCircle
		, "System.AI.NavDrivablePath.Dubins.UTurnIntoALaneTwoRadiiAwayIsAHalfCircle");

	struct FNavDrivablePathTest_DubinsLocationAtDistanceAndTessellationFollowThePath : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FDirectedLocation2D From(FVector2D(1., 2.), 0.3);
			const FDirectedLocation2D To(FVector2D(-5., 7.), 2.5);
			FArcPath Path;
			AITEST_TRUE("a word exists", TrySolveShortestPath(From, To, 2., Path));
			AITEST_TRUE("distance 0 is the start", Path.GetDirectedLocationAtDistance(0.).Equals(From, DubinsFineTolerance, DubinsFineTolerance));
			AITEST_TRUE("full distance is the goal"
				, Path.GetDirectedLocationAtDistance(Path.GetLength()).Equals(To, DubinsCoarseTolerance, DubinsCoarseTolerance));

			TArray<FVector2D> Points;
			TArray<int32> PrimitiveIndexPerPoint;
			Path.Tessellate(DubinsChordTolerance, Points, PrimitiveIndexPerPoint);
			AITEST_TRUE("polyline has interior points", Points.Num() > 3);
			AITEST_EQUAL("one primitive index per point", PrimitiveIndexPerPoint.Num(), Points.Num());
			AITEST_TRUE("polyline starts at the start", Points[0].Equals(From.Location, DubinsFineTolerance));
			AITEST_TRUE("polyline ends at the goal", Points.Last().Equals(To.Location, DubinsCoarseTolerance));
			double PolylineLength = 0.;
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				PolylineLength += FVector2D::Distance(Points[Index - 1], Points[Index]);
			}

			AITEST_TRUE("chords are shorter than arcs", PolylineLength <= Path.GetLength() + DubinsFineTolerance);
			AITEST_TRUE("chords are close to the arcs", PolylineLength >= Path.GetLength() * DubinsMinChordLengthFraction);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_DubinsLocationAtDistanceAndTessellationFollowThePath
		, "System.AI.NavDrivablePath.Dubins.LocationAtDistanceAndTessellationFollowThePath");

	struct FNavDrivablePathTest_DubinsShortestPathInsideFallsBackToALongerWord : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// From a 60 degree heading at (5, 7.5) to a reversed heading at (55, 8.5) with radius 4, the shortest word swings up to y 16.5
			// and the next one stays between y 0.5 and 9.5, by the Dubins formulas on these inputs.
			FPolygonFreeSpace FreeSpace(60., DubinsBoxContainmentTolerance);
			AddRectangle(FreeSpace, 0., 0., 60., 10.);
			const FDirectedLocation2D From(FVector2D(5., 7.5), UE_DOUBLE_PI / 3.);
			const FDirectedLocation2D To(FVector2D(55., 8.5), UE_DOUBLE_PI);
			FArcPath Shortest;
			FArcPath Fitting;
			AITEST_TRUE("an obstacle-free word exists", TrySolveShortestPath(From, To, 4., Shortest));
			AITEST_FALSE("the shortest word swings out of the box", FreeSpace.IsArcPathInside(Shortest));
			AITEST_TRUE("a longer word fits the box", Dubins::SolveShortestPathInside(From, To, 4., FreeSpace, Fitting));
			AITEST_TRUE("the fitting word is longer than the free one", Fitting.GetLength() > Shortest.GetLength() + DubinsCoarseTolerance);
			AITEST_TRUE("the fitting word stays inside", FreeSpace.IsArcPathInside(Fitting));

			// A box too narrow for any word's swing forces none.
			FPolygonFreeSpace Narrow(60., DubinsBoxContainmentTolerance);
			AddRectangle(Narrow, 0., 7., 60., 9.);
			AITEST_FALSE("the free word leaves the narrow box", Narrow.IsArcPathInside(Shortest));
			AITEST_FALSE("no word fits a box narrower than every swing", Dubins::SolveShortestPathInside(From, To, 4., Narrow, Fitting));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_DubinsShortestPathInsideFallsBackToALongerWord
		, "System.AI.NavDrivablePath.Dubins.ShortestPathInsideFallsBackToALongerWord");
}
