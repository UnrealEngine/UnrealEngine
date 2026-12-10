// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "OpacityMicromapCurve.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::OpacityMicromap::Tests
{
	static constexpr uint32 MaxTestedSubdivisionLevel = 6;

	static int64 Orient(const FIntPoint& A, const FIntPoint& B, const FIntPoint& C)
	{
		return int64(B.X - A.X) * int64(C.Y - A.Y) - int64(B.Y - A.Y) * int64(C.X - A.X);
	}

	static int32 CountSharedCorners(const FMicroTriangleCorners& A, const FMicroTriangleCorners& B)
	{
		int32 NumShared = 0;
		for (const FIntPoint& CornerA : A.Corners)
		{
			for (const FIntPoint& CornerB : B.Corners)
			{
				NumShared += CornerA == CornerB ? 1 : 0;
			}
		}
		return NumShared;
	}

	static bool IsInsideOrOn(const FMicroTriangleCorners& Triangle, const FIntPoint& Point)
	{
		const int64 Edge0 = Orient(Triangle.Corners[0], Triangle.Corners[1], Point);
		const int64 Edge1 = Orient(Triangle.Corners[1], Triangle.Corners[2], Point);
		const int64 Edge2 = Orient(Triangle.Corners[2], Triangle.Corners[0], Point);
		return (Edge0 >= 0 && Edge1 >= 0 && Edge2 >= 0) || (Edge0 <= 0 && Edge1 <= 0 && Edge2 <= 0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOpacityMicromapCurveTest, "System.Renderer.RayTracing.OpacityMicromapCurve", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOpacityMicromapCurveTest::RunTest(const FString& Parameters)
{
	using namespace UE::OpacityMicromap;
	using namespace UE::OpacityMicromap::Tests;

	for (uint32 Level = 0; Level <= MaxTestedSubdivisionLevel; ++Level)
	{
		const uint32 NumMicroTriangles = GetNumMicroTriangles(Level);

		for (uint32 Index = 0; Index < NumMicroTriangles; ++Index)
		{
			const FMicroTriangleCorners Micro = GetMicroTriangleCorners(Index, Level);

			// Every micro-triangle covers one lattice half-cell, so with the round trip below they tile the base triangle exactly once.
			const int64 DoubleArea = Orient(Micro.Corners[0], Micro.Corners[1], Micro.Corners[2]);
			if (!TestEqual(FString::Printf(TEXT("Level %u micro-triangle %u area"), Level, Index), FMath::Abs(DoubleArea), int64(1)))
			{
				return false;
			}

			// Winding flips once for every middle (1) or nearest-C (3) child on the path from the root.
			int32 NumFlips = 0;
			for (uint32 Digit = 0; Digit < Level; ++Digit)
			{
				const uint32 Child = (Index >> (2 * Digit)) & 3;
				NumFlips += (Child == 1 || Child == 3) ? 1 : 0;
			}
			const int64 ExpectedSign = (NumFlips % 2) == 0 ? 1 : -1;
			if (!TestEqual(FString::Printf(TEXT("Level %u micro-triangle %u winding"), Level, Index), FMath::Sign(DoubleArea), ExpectedSign))
			{
				return false;
			}

			const FIntPoint TripledCentroid = Micro.Corners[0] + Micro.Corners[1] + Micro.Corners[2];
			if (!TestEqual(FString::Printf(TEXT("Level %u micro-triangle %u round trip"), Level, Index), FindMicroTriangle(TripledCentroid, Level), Index))
			{
				return false;
			}

			// The curve is connected through corners: consecutive micro-triangles always share at least one.
			if (Index > 0)
			{
				const FMicroTriangleCorners Previous = GetMicroTriangleCorners(Index - 1, Level);
				if (!TestTrue(FString::Printf(TEXT("Level %u micro-triangles %u and %u are connected"), Level, Index - 1, Index), CountSharedCorners(Previous, Micro) >= 1))
				{
					return false;
				}
			}

			// Child index >> 2 is the parent at the previous level.
			if (Level > 0)
			{
				FMicroTriangleCorners Parent = GetMicroTriangleCorners(Index >> 2, Level - 1);
				for (FIntPoint& Corner : Parent.Corners)
				{
					Corner *= 2;
				}

				for (const FIntPoint& Corner : Micro.Corners)
				{
					if (!TestTrue(FString::Printf(TEXT("Level %u micro-triangle %u inside its parent"), Level, Index), IsInsideOrOn(Parent, Corner)))
					{
						return false;
					}
				}
			}
		}
	}

	// The level 1 children are the corner children nearest V0, V1 and V2, entered at V0 and left at V2.
	const FMicroTriangleCorners First = GetMicroTriangleCorners(0, 1);
	const FMicroTriangleCorners Last = GetMicroTriangleCorners(3, 1);
	TestTrue(TEXT("Curve starts at V0"), First.Corners[0] == FIntPoint(0, 0));
	TestTrue(TEXT("Child 2 is nearest V1"), GetMicroTriangleCorners(2, 1).Corners[1] == FIntPoint(2, 0));
	TestTrue(TEXT("Curve ends at V2"), Last.Corners[2] == FIntPoint(0, 2));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
