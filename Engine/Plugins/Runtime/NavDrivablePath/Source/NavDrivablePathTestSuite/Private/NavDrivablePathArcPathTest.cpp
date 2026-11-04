// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Logging/LogVerbosity.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Chord tolerance of the tessellation tests. */
		constexpr double ArcPathChordTolerance = 0.1;

		/** Slack of a location or heading reached by advancing along a primitive. */
		constexpr double ArcPathRoundingTolerance = 1e-9;

		/** Slack of a value copied or summed, which rounding barely touches. */
		constexpr double ArcPathExactTolerance = 1e-12;
	}

	struct FNavDrivablePathTest_ArcPathTessellateKeepsChordErrorUnderTolerance : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const double Radius = 10.;
			const FDirectedLocation2D Start(FVector2D(0., 0.), 0.);
			const FArcPath Path = MakeSinglePrimitivePath(Start, EArcPathPrimitive::TurnLeft, Radius * UE_DOUBLE_HALF_PI, Radius);
			const FVector2D Center = FArcPath::GetArcCenter(Path.Start, EArcPathPrimitive::TurnLeft, Radius);
			TArray<FVector2D> Points;
			TArray<int32> PrimitiveIndexPerPoint;
			Path.Tessellate(ArcPathChordTolerance, Points, PrimitiveIndexPerPoint);
			AITEST_TRUE("quarter circle needs several chords", Points.Num() >= 4);
			AITEST_TRUE("polyline ends at the arc end", Points.Last().Equals(Path.GetEnd().Location, ArcPathRoundingTolerance));
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				const FVector2D ChordMidpoint = 0.5 * (Points[Index - 1] + Points[Index]);
				const double Sagitta = Radius - FVector2D::Distance(ChordMidpoint, Center);
				AITEST_TRUE("chord midpoint stays within tolerance of the circle"
					, Sagitta >= -ArcPathRoundingTolerance && Sagitta <= ArcPathChordTolerance + ArcPathRoundingTolerance);
				AITEST_EQUAL("every point belongs to the only primitive", PrimitiveIndexPerPoint[Index], 0);
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_ArcPathTessellateKeepsChordErrorUnderTolerance
		, "System.AI.NavDrivablePath.ArcPath.TessellateKeepsChordErrorUnderTolerance");

	struct FNavDrivablePathTest_ArcPathTessellateWithoutAToleranceReturnsTheEndPoints : FAITestBase
	{
		virtual bool InstantTest() override
		{
			GetTestRunner().AddExpectedMessage(TEXT("needs a positive chord tolerance"), ELogVerbosity::Warning);
			const double Radius = 10.;
			const FDirectedLocation2D Start(FVector2D(0., 0.), 0.);
			const FArcPath Path = MakeSinglePrimitivePath(Start, EArcPathPrimitive::TurnLeft, Radius * UE_DOUBLE_HALF_PI, Radius);
			TArray<FVector2D> Points;
			TArray<int32> PrimitiveIndexPerPoint;
			Path.Tessellate(0., Points, PrimitiveIndexPerPoint);
			AITEST_EQUAL("the start and the arc end alone", Points.Num(), 2);
			AITEST_TRUE("the polyline ends at the arc end", Points.Last().Equals(Path.GetEnd().Location, ArcPathRoundingTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_ArcPathTessellateWithoutAToleranceReturnsTheEndPoints
		, "System.AI.NavDrivablePath.ArcPath.TessellateWithoutAToleranceReturnsTheEndPoints");

	struct FNavDrivablePathTest_ArcPathTurnDirectionsMatchWorldHandedness : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// Facing +X in world space (Z up), +Y is the agent's right; a right turn must end with a heading toward +Y.
			const double Radius = 10.;
			const FDirectedLocation2D Start(FVector2D(0., 0.), 0.);
			const FArcPath RightTurn = MakeSinglePrimitivePath(Start, EArcPathPrimitive::TurnRight, Radius * UE_DOUBLE_HALF_PI, Radius);
			const FDirectedLocation2D End = RightTurn.GetEnd();
			AITEST_TRUE("right turn ends facing +Y", End.GetDirection().Equals(FVector2D(0., 1.), ArcPathRoundingTolerance));
			AITEST_TRUE("right turn ends at the quarter-circle point", End.Location.Equals(FVector2D(Radius, Radius), ArcPathRoundingTolerance));

			const FArcPath LeftTurn = MakeSinglePrimitivePath(Start, EArcPathPrimitive::TurnLeft, Radius * UE_DOUBLE_HALF_PI, Radius);
			AITEST_TRUE("left turn ends facing -Y", LeftTurn.GetEnd().GetDirection().Equals(FVector2D(0., -1.), ArcPathRoundingTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_ArcPathTurnDirectionsMatchWorldHandedness
		, "System.AI.NavDrivablePath.ArcPath.TurnDirectionsMatchWorldHandedness");

	struct FNavDrivablePathTest_ArcPathAppendMergesSameTypePrimitives : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FArcPath First = MakeSinglePrimitivePath(FDirectedLocation2D(FVector2D(0., 0.), 0.), EArcPathPrimitive::TurnRight, 1., 3.);
			FArcPath Second = MakeSinglePrimitivePath(First.GetEnd(), EArcPathPrimitive::TurnRight, 2., 3.);
			FArcPath::FPrimitive& Straight = Second.Primitives.AddDefaulted_GetRef();
			Straight.Type = EArcPathPrimitive::Straight;
			Straight.Length = 5.;
			const FDirectedLocation2D ExpectedEnd = Second.GetEnd();

			First.Append(Second);
			AITEST_EQUAL("the two arcs merged into one", First.Primitives.Num(), 2);
			AITEST_TRUE("merged arc length adds up", FMath::IsNearlyEqual(First.Primitives[0].Length, 3., ArcPathExactTolerance));
			AITEST_TRUE("appended path ends where the second one did"
				, First.GetEnd().Equals(ExpectedEnd, ArcPathRoundingTolerance, ArcPathRoundingTolerance));
			AITEST_TRUE("total length adds up", FMath::IsNearlyEqual(First.GetLength(), 8., ArcPathExactTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_ArcPathAppendMergesSameTypePrimitives
		, "System.AI.NavDrivablePath.ArcPath.AppendMergesSameTypePrimitives");

	struct FNavDrivablePathTest_ArcPathAppendOntoEmptyTakesTheStart : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FArcPath Word = MakeSinglePrimitivePath(FDirectedLocation2D(FVector2D(7., -3.), 1.2), EArcPathPrimitive::Straight, 4., 0.);
			FArcPath Chain;
			Chain.Append(Word);
			AITEST_TRUE("empty chain adopts the appended start", Chain.Start.Equals(Word.Start, ArcPathExactTolerance, ArcPathExactTolerance));
			AITEST_TRUE("chain ends where the word ends", Chain.GetEnd().Equals(Word.GetEnd(), ArcPathRoundingTolerance, ArcPathRoundingTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_ArcPathAppendOntoEmptyTakesTheStart
		, "System.AI.NavDrivablePath.ArcPath.AppendOntoEmptyTakesTheStart");
}
