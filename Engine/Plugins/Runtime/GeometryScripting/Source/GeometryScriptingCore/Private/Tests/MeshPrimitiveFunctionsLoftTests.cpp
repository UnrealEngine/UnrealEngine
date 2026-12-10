// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

namespace UE::GeometryScriptTests::LoftLocals
{

static FGeometryScriptPolyPath MakeRingPath(const double Radius, const int32 NumPoints, const double Z, const bool bClosedLoop)
{
	FGeometryScriptPolyPath PolyPath;
	PolyPath.Reset(NumPoints);
	for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI * PointIndex / NumPoints;
		PolyPath.Path->Add(FVector(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), Z));
	}
	PolyPath.bClosedLoop = bClosedLoop;
	return PolyPath;
}

} // namespace UE::GeometryScriptTests::LoftLocals


// Regression test for the AppendLoftPolyPaths editor crash (UE-401393): lofting a mixed
// set of closed and open PolyPaths used to hit a TArray self-aliasing assert (Array.h
// CheckAddress) in the loop-opening step, which appended a closed path's own first
// element to its point array.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptLoftPolyPathsMixedTest,
	"GeometryScript.Primitives.AppendLoftPolyPaths.MixedClosedOpen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptLoftPolyPathsMixedTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::LoftLocals;

	constexpr double Radius = 50.0;
	constexpr int32 NumPoints = 12;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();

	TArray<FGeometryScriptPolyPath> LoftCurves;
	LoftCurves.Add(MakeRingPath(Radius, NumPoints, 0.0, /*bClosedLoop*/ true));
	LoftCurves.Add(MakeRingPath(Radius, NumPoints, 100.0, /*bClosedLoop*/ false));

	// This call crashed before the fix.
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendLoftPolyPaths(
		Mesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, LoftCurves, FGeometryScriptLoftOptions(), Debug);

	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);
	UTEST_GREATER("Mixed closed/open loft produced triangles", Mesh->GetMeshRef().TriangleCount(), 0);

	const UE::Geometry::FAxisAlignedBox3d Bounds = Mesh->GetMeshRef().GetBounds();
	UTEST_TRUE("Loft spans the two rings in Z", FMath::Abs(Bounds.Dimension(2) - 100.0) < 1.0);
	UTEST_TRUE("Loft matches the ring diameter in X", FMath::Abs(Bounds.Dimension(0) - 2.0 * Radius) < 2.0);

	// The input paths must not have been modified by the loop-opening step (the pre-fix
	// bug appended the closed path's first point to its own array).
	UTEST_EQUAL("Closed input path point count unchanged", LoftCurves[0].Path->Num(), NumPoints);
	UTEST_EQUAL("Open input path point count unchanged", LoftCurves[1].Path->Num(), NumPoints);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
