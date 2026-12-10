// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshSamplingFunctions.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

// Tests for UE-402042: point sampling must terminate on degenerate and non-finite triangles.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPointSamplingDegenerateTriangleTest,
	"GeometryScript.Sampling.ComputePointSampling.DegenerateTriangles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPointSamplingDegenerateTriangleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	// Mesh with a non-finite vertex: the legacy rejection sampler must terminate
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	Mesh->EditMesh([](FDynamicMesh3& EditMesh)
	{
		EditMesh.Clear();
		// Set the component after construction, which skips the constructor's NaN diagnostic
		FVector3d NaNVertex(0, 0, 0);
		NaNVertex.X = std::numeric_limits<double>::quiet_NaN();
		EditMesh.AppendVertex(NaNVertex);
		EditMesh.AppendVertex(FVector3d(100, 0, 0));
		EditMesh.AppendVertex(FVector3d(0, 100, 0));
		EditMesh.AppendTriangle(0, 1, 2);
		// And a normal triangle so the sampler has valid work too
		EditMesh.AppendVertex(FVector3d(0, 0, 100));
		EditMesh.AppendVertex(FVector3d(100, 0, 100));
		EditMesh.AppendVertex(FVector3d(0, 100, 100));
		EditMesh.AppendTriangle(3, 4, 5);
	});

	FGeometryScriptMeshPointSamplingOptions Options;
	Options.SamplingRadius = 10.0;
	Options.MaxNumSamples = 16;
	Options.SamplingMethodVersion = 0; // legacy rejection sampling

	TArray<FTransform> Samples;
	FGeometryScriptIndexList TriangleIDs;
	UGeometryScriptLibrary_MeshSamplingFunctions::ComputePointSampling(Mesh, Options, Samples, TriangleIDs, Debug);
	UTEST_TRUE("Sampling terminated and produced samples", Samples.Num() > 0);
	for (const int32 TriangleID : *TriangleIDs.List)
	{
		UTEST_NOT_EQUAL("No sample lies on the non-finite triangle", TriangleID, 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPointSamplingHugeTriangleTest,
	"GeometryScript.Sampling.ComputePointSampling.HugeCoordinates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPointSamplingHugeTriangleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	struct FHugeTriangleCase
	{
		const TCHAR* Name;
		FVector3d A, B, C;
	};
	const FHugeTriangleCase Cases[] = {
		// Centroid overflows a double, so the legacy projection is not finite
		{ TEXT("Overflowing centroid"), FVector3d(1e308, 0, 0), FVector3d(1e308, 1, 0), FVector3d(1e308, 0, 1) },
		// Edge overflows a double, which NormalArea reports as a zero area
		{ TEXT("Overflowing edge"), FVector3d(-1e308, 0, 0), FVector3d(1e308, 0, 0), FVector3d(0, 1, 0) },
		// Finite vertices, edges and area, but the legacy projection of the long edge overflows
		{ TEXT("Overflowing projected edge"), FVector3d(0, 0, 0), FVector3d(1.2e308, 1.2e308, 1.7e308), FVector3d(0, 0, 1e-160) },
	};

	for (const FHugeTriangleCase& Case : Cases)
	{
		UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
		Mesh->EditMesh([&Case](FDynamicMesh3& EditMesh)
		{
			EditMesh.Clear();
			EditMesh.AppendVertex(Case.A);
			EditMesh.AppendVertex(Case.B);
			EditMesh.AppendVertex(Case.C);
			EditMesh.AppendTriangle(0, 1, 2);
		});

		FGeometryScriptMeshPointSamplingOptions Options;
		Options.SamplingRadius = 0.1f;
		Options.MaxNumSamples = 16;
		Options.SamplingMethodVersion = 0; // legacy rejection sampling

		TArray<FTransform> Samples;
		FGeometryScriptIndexList TriangleIDs;
		UGeometryScriptLibrary_MeshSamplingFunctions::ComputePointSampling(Mesh, Options, Samples, TriangleIDs, Debug);
		UTEST_EQUAL(FString::Printf(TEXT("%s: triangle is excluded from sampling"), Case.Name), Samples.Num(), 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPointSamplingExcludedTriangleSpacingTest,
	"GeometryScript.Sampling.ComputePointSampling.ExcludedTriangleSpacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPointSamplingExcludedTriangleSpacingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	// An excluded triangle whose vertices span an overflowing range must not break spacing on a normal triangle
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	Mesh->EditMesh([](FDynamicMesh3& EditMesh)
	{
		EditMesh.Clear();
		EditMesh.AppendVertex(FVector3d(-1e308, 0, 0));
		EditMesh.AppendVertex(FVector3d(1e308, 0, 0));
		EditMesh.AppendVertex(FVector3d(0, 1, 0));
		EditMesh.AppendTriangle(0, 1, 2);
		EditMesh.AppendVertex(FVector3d(0, 0, 100));
		EditMesh.AppendVertex(FVector3d(100, 0, 100));
		EditMesh.AppendVertex(FVector3d(0, 100, 100));
		EditMesh.AppendTriangle(3, 4, 5);
	});

	FGeometryScriptMeshPointSamplingOptions Options;
	Options.SamplingRadius = 5.0f;

	TArray<FTransform> Samples;
	FGeometryScriptIndexList TriangleIDs;
	UGeometryScriptLibrary_MeshSamplingFunctions::ComputePointSampling(Mesh, Options, Samples, TriangleIDs, Debug);
	UTEST_TRUE("Normal triangle produced several samples", Samples.Num() > 1);
	for (const int32 TriangleID : *TriangleIDs.List)
	{
		UTEST_EQUAL("Samples lie only on the normal triangle", TriangleID, 1);
	}

	const double MinSpacing = 2.0 * Options.SamplingRadius * (1.0 - 1e-6);
	for (int32 FirstIndex = 0; FirstIndex < Samples.Num(); ++FirstIndex)
	{
		for (int32 SecondIndex = FirstIndex + 1; SecondIndex < Samples.Num(); ++SecondIndex)
		{
			const double Distance = FVector3d::Distance(Samples[FirstIndex].GetLocation(), Samples[SecondIndex].GetLocation());
			if (Distance < MinSpacing)
			{
				AddError(FString::Printf(TEXT("Samples %d and %d are %f apart, closer than %f"), FirstIndex, SecondIndex, Distance, MinSpacing));
				return false;
			}
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
