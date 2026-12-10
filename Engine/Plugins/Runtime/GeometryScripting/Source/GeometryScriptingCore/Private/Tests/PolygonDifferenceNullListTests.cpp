// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Curve/GeneralPolygon2.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/PolygonFunctions.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPolygonDifferenceNullListTest,
	"GeometryScript.Polygons.DifferenceNullSubtractList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPolygonDifferenceNullListTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;

	const FPolygon2d Square(TArray<FVector2d>{ FVector2d(-1, -1), FVector2d(1, -1), FVector2d(1, 1), FVector2d(-1, 1) });

	FGeometryScriptGeneralPolygonList PolygonList;
	PolygonList.Reset();
	PolygonList.Polygons->Emplace(Square);

	// Default-constructed list has no polygon array
	const FGeometryScriptGeneralPolygonList NullList;
	UTEST_FALSE("Subtract list has no polygon array", NullList.Polygons.IsValid());

	const FGeometryScriptGeneralPolygonList Result = UGeometryScriptLibrary_PolygonListFunctions::PolygonsDifference(PolygonList, NullList);
	UTEST_TRUE("Result has a polygon array", Result.Polygons.IsValid());
	UTEST_EQUAL("Subtracting nothing keeps the input polygon", Result.Polygons->Num(), 1);
	UTEST_TRUE("Subtracting nothing keeps the input shape", (*Result.Polygons)[0].GetOuter().GetVertices() == Square.GetVertices());
	UTEST_TRUE("Result does not share the input array", Result.Polygons.Get() != PolygonList.Polygons.Get());

	// Null input list gives an empty result
	const FGeometryScriptGeneralPolygonList NullInputResult = UGeometryScriptLibrary_PolygonListFunctions::PolygonsDifference(NullList, PolygonList);
	UTEST_TRUE("Null input result has a polygon array", NullInputResult.Polygons.IsValid());
	UTEST_EQUAL("Null input result is empty", NullInputResult.Polygons->Num(), 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
