// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Curve/GeneralPolygon2.h"
#include "Curve/PolygonIntersectionUtils.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/PolygonFunctions.h"
#include "Misc/AutomationTest.h"

// Tests for UE-402041: polygon booleans must survive holes outside their outlines and degenerate outlines.

namespace UE::GeometryScriptTests::PolygonBooleanRangeLocals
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

} // namespace UE::GeometryScriptTests::PolygonBooleanRangeLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPolygonBooleanRangeTest,
	"GeometryScript.Polygons.BooleanCoordinateRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPolygonBooleanRangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::PolygonBooleanRangeLocals;
	using namespace UE::Geometry;

	// A hole far outside its outline must not overflow the integer coordinate conversion
	{
		// The hole starts inside the outline and runs out to 1e8, so a bad conversion of its far
		// points changes the notch it cuts into the result
		FGeneralPolygon2d PolygonWithFarHole(MakeSquare(FVector2d::Zero(), 10.0));
		const FPolygon2d FarHole(TArray<FVector2d>{ FVector2d(-5, -5), FVector2d(-5, 5), FVector2d(1e8, 5), FVector2d(1e8, -5) });
		PolygonWithFarHole.AddHole(FarHole, false, false);

		const FGeometryScriptGeneralPolygonList ListA = MakePolygonList({ PolygonWithFarHole });
		const FGeometryScriptGeneralPolygonList ListB = MakePolygonList({ FGeneralPolygon2d(MakeSquare(FVector2d::Zero(), 8.0)) });

		const FGeometryScriptGeneralPolygonList Result = UGeometryScriptLibrary_PolygonListFunctions::PolygonsIntersection(ListA, ListB);
		UTEST_EQUAL("Intersection with a far hole produced one polygon", Result.Polygons->Num(), 1);
		// Inner 16x16 square minus the 13x10 notch from x = -5 to its edge at x = 8
		UTEST_TRUE("The far hole cuts the expected notch", FMath::IsNearlyEqual((*Result.Polygons)[0].GetOuter().Area(), 126.0, 0.01));
		const FPolygon2d& Outer = (*Result.Polygons)[0].GetOuter();
		UTEST_FALSE("The notch covers the center", Outer.Contains(FVector2d(0, 0)));
		UTEST_TRUE("The notch does not reach the left side", Outer.Contains(FVector2d(-7, 0)));
		UTEST_TRUE("The notch does not reach the top", Outer.Contains(FVector2d(0, 7)));
	}

	// All-degenerate outlines (zero coordinate range) must not divide by zero
	{
		const FGeneralPolygon2d DegeneratePolygon(FPolygon2d(TArray<FVector2d>{ FVector2d(5, 5), FVector2d(5, 5), FVector2d(5, 5) }));
		const FGeometryScriptGeneralPolygonList List = MakePolygonList({ DegeneratePolygon });
		const FGeometryScriptGeneralPolygonList Result = UGeometryScriptLibrary_PolygonListFunctions::PolygonsIntersection(List, List);
		UTEST_EQUAL("Degenerate intersection is empty", Result.Polygons->Num(), 0);

		// The script wrapper drops the success flag, so check it on the array API
		const TArray<FGeneralPolygon2d> Polygons = { DegeneratePolygon };
		TArray<FGeneralPolygon2d> ArrayResult;
		UTEST_TRUE("Degenerate array intersection succeeds", PolygonsIntersection(Polygons, Polygons, ArrayResult));
		UTEST_EQUAL("Degenerate array intersection is empty", ArrayResult.Num(), 0);
	}

	// A tiny but valid polygon keeps its shape: only a zero range is replaced
	{
		constexpr double HalfSize = 1e-25;
		const FGeometryScriptGeneralPolygonList List = MakePolygonList({ FGeneralPolygon2d(MakeSquare(FVector2d::Zero(), HalfSize)) });
		const FGeometryScriptGeneralPolygonList Result = UGeometryScriptLibrary_PolygonListFunctions::PolygonsIntersection(List, List);
		UTEST_EQUAL("Tiny square intersection produced one polygon", Result.Polygons->Num(), 1);
		const double ExpectedArea = 4.0 * HalfSize * HalfSize;
		UTEST_TRUE("Tiny square keeps its area", FMath::IsNearlyEqual((*Result.Polygons)[0].GetOuter().Area(), ExpectedArea, 1e-3 * ExpectedArea));
	}

	// Finite coordinates whose combined range overflows a double must fail cleanly
	{
		constexpr double HalfSize = 1e300;
		const FGeneralPolygon2d FarLeft(MakeSquare(FVector2d(-1e308, 0), HalfSize));
		const FGeneralPolygon2d FarRight(MakeSquare(FVector2d(1e308, 0), HalfSize));

		const TArray<FGeneralPolygon2d> Polygons = { FarLeft, FarRight };
		TArray<FGeneralPolygon2d> ArrayResult;
		UTEST_FALSE("Array intersection fails on an overflowing range", PolygonsIntersection(Polygons, Polygons, ArrayResult));
		UTEST_EQUAL("Failed array intersection has no output", ArrayResult.Num(), 0);

		TArray<FGeneralPolygon2d> UnionResult = { FarLeft };
		UTEST_FALSE("Union fails on an overflowing range", PolygonsUnion(Polygons, UnionResult, false));
		UTEST_EQUAL("Failed union without input copy leaves the output empty", UnionResult.Num(), 0);

		// The input copy on failure must survive an input view into the output array
		TArray<FGeneralPolygon2d> AliasedResult = { FGeneralPolygon2d(MakeSquare(FVector2d::Zero(), 1.0)), FarLeft, FarRight };
		const TArrayView<const FGeneralPolygon2d> AliasedInput(AliasedResult.GetData() + 1, 2);
		UTEST_FALSE("Union of an aliased subrange fails on an overflowing range", PolygonsUnion(AliasedInput, AliasedResult, true));
		UTEST_EQUAL("Failed aliased union copies the viewed input", AliasedResult.Num(), 2);
		UTEST_TRUE("Copied input keeps the first viewed polygon", AliasedResult[0].GetOuter().GetVertices() == FarLeft.GetOuter().GetVertices());
		UTEST_TRUE("Copied input keeps the second viewed polygon", AliasedResult[1].GetOuter().GetVertices() == FarRight.GetOuter().GetVertices());

		TArray<FGeneralPolygon2d> SelfResult = Polygons;
		UTEST_FALSE("Union in place fails on an overflowing range", PolygonsUnion(SelfResult, SelfResult, true));
		UTEST_EQUAL("Failed in-place union keeps the input", SelfResult.Num(), 2);
		UTEST_TRUE("In-place input keeps its first polygon", SelfResult[0].GetOuter().GetVertices() == FarLeft.GetOuter().GetVertices());

		FIntersectGeneralPolygon2GeneralPolygon2d PairIntersection(FarLeft, FarRight);
		UTEST_FALSE("Two-polygon intersection fails on an overflowing range", PairIntersection.ComputeResult());
		UTEST_EQUAL("Failed two-polygon intersection has no output", PairIntersection.Result.Num(), 0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
