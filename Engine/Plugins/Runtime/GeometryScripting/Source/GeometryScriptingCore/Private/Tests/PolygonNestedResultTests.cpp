// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Curve/GeneralPolygon2.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/PolygonFunctions.h"
#include "HAL/Thread.h"
#include "Misc/AutomationTest.h"
#include "Templates/Greater.h"

// Tests for UE-402041: deeply nested polygon results must not overflow the stack.

namespace UE::GeometryScriptTests::PolygonNestedResultLocals
{

using namespace UE::Geometry;

static FPolygon2d MakeSquare(const FVector2d Center, const double HalfSize, const bool bReversed = false)
{
	TArray<FVector2d> Vertices = {
		Center + FVector2d(-HalfSize, -HalfSize),
		Center + FVector2d(HalfSize, -HalfSize),
		Center + FVector2d(HalfSize, HalfSize),
		Center + FVector2d(-HalfSize, HalfSize) };
	if (bReversed)
	{
		Algo::Reverse(Vertices);
	}
	return FPolygon2d(Vertices);
}

static FGeometryScriptGeneralPolygonList MakePolygonList(const TArray<FGeneralPolygon2d>& Polygons)
{
	FGeometryScriptGeneralPolygonList List;
	List.Reset();
	*List.Polygons = Polygons;
	return List;
}

} // namespace UE::GeometryScriptTests::PolygonNestedResultLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPolygonNestedResultTest,
	"GeometryScript.Polygons.DeeplyNestedResults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPolygonNestedResultTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::PolygonNestedResultLocals;
	using namespace UE::Geometry;

	// Deeply nested results convert iteratively with correct hole parenting. The union runs on a
	// thread with a small stack, so code that recurses once per nesting level overflows it; the
	// ring count stays small because the boolean itself slows down with nesting depth.
	{
		constexpr int32 NumRings = 4000;
		constexpr uint32 SmallStackSize = 128 * 1024;
		TArray<FGeneralPolygon2d> Rings;
		Rings.Reserve(NumRings);
		for (int32 RingIndex = 0; RingIndex < NumRings; ++RingIndex)
		{
			const double HalfSize = double(NumRings + 1 - RingIndex);
			// Alternate winding so each square nests inside the previous one
			Rings.Emplace(MakeSquare(FVector2d::Zero(), HalfSize, (RingIndex % 2) == 1));
		}

		const FGeometryScriptGeneralPolygonList List = MakePolygonList(Rings);
		FGeometryScriptGeneralPolygonList Result;
		const auto RunUnion = [&List, &Result]()
		{
			Result = UGeometryScriptLibrary_PolygonListFunctions::PolygonsUnion(List, false);
		};
		if (FPlatformProcess::SupportsMultithreading())
		{
			FThread UnionThread(TEXT("PolygonNestedResultTest"), RunUnion, SmallStackSize);
			UnionThread.Join();
		}
		else
		{
			RunUnion();
		}

		UTEST_TRUE("Union produced a result", Result.Polygons.IsValid());
		UTEST_EQUAL("Each outer/hole pair became one polygon", Result.Polygons->Num(), NumRings / 2);
		TArray<double> OuterWidths;
		for (const FGeneralPolygon2d& Polygon : *Result.Polygons)
		{
			UTEST_EQUAL("Each nested polygon has one hole", Polygon.GetHoles().Num(), 1);
			// Rings are one unit apart, so the hole is the next ring in
			const double OuterWidth = Polygon.GetOuter().Bounds().Width();
			const double HoleWidth = Polygon.GetHoles()[0].Bounds().Width();
			UTEST_TRUE("Each hole is the ring just inside its outer", FMath::IsNearlyEqual(HoleWidth, OuterWidth - 2.0, 0.01));
			OuterWidths.Add(OuterWidth);
		}

		// Every second ring is an outer, so the outers are distinct and step down by 4
		OuterWidths.Sort(TGreater<double>());
		for (int32 OuterIndex = 0; OuterIndex < OuterWidths.Num(); ++OuterIndex)
		{
			const double ExpectedWidth = 2.0 * double(NumRings + 1 - 2 * OuterIndex);
			UTEST_TRUE(*FString::Printf(TEXT("Outer %d has the expected width"), OuterIndex), FMath::IsNearlyEqual(OuterWidths[OuterIndex], ExpectedWidth, 0.01));
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
