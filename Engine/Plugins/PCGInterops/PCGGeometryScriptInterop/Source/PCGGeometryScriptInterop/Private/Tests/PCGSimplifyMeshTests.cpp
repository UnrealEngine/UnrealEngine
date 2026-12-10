// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGSimplifyMesh.h"
#include "Tests/PCGDynamicMeshTestHelpers.h"
#include "Tests/PCGTestsCommon.h"

#include "Data/PCGDynamicMeshData.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSimplifyMeshTest, FPCGTestBaseClass, "Plugins.PCG.GeometryScriptInterop.SimplifyMesh", PCGTestsCommon::TestFlags)

bool FPCGSimplifyMeshTest::RunTest(const FString& Parameters)
{
	using namespace PCGDynamicMeshTestHelpers;

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::TriangleCount;
		Settings->TriangleCount = 100;

		const UPCGDynamicMeshData* Output = Run(TestData, MakeBox(/*Steps=*/4));
		UTEST_NOT_NULL("Simplify to a triangle count outputs one mesh", Output);
		UTEST_TRUE("Simplify to 100 triangles keeps at most 100 triangles", GetNumTriangles(Output) <= 100);
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::TrianglePercentage;
		Settings->TrianglePercentage = 50.0;

		UPCGDynamicMeshData* Input = MakeBox(/*Steps=*/4);
		const int32 NumInputTriangles = GetNumTriangles(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Simplify to a percentage outputs one mesh", Output);
		UTEST_TRUE("Simplify to 50% keeps at most half the triangles", GetNumTriangles(Output) <= NumInputTriangles / 2);
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::VertexCount;
		Settings->VertexCount = 50;

		const UPCGDynamicMeshData* Output = Run(TestData, MakeBox(/*Steps=*/4));
		UTEST_NOT_NULL("Simplify to a vertex count outputs one mesh", Output);
		UTEST_TRUE("Simplify to 50 vertices keeps at most 50 vertices", Output->GetDynamicMesh()->GetMeshRef().VertexCount() <= 50);
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::Tolerance;
		Settings->Tolerance = 1.0f;

		UPCGDynamicMeshData* Input = MakeBox(/*Steps=*/4);
		const int32 NumInputTriangles = GetNumTriangles(Input);
		const FBox InputBounds = GetBounds(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Simplify to a tolerance outputs one mesh", Output);
		UTEST_TRUE("Simplify to a tolerance removes triangles from the flat sides", GetNumTriangles(Output) < NumInputTriangles);
		UTEST_TRUE("Simplify to a tolerance keeps the shape", GetBounds(Output).Equals(InputBounds, Settings->Tolerance));
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::EdgeLength;
		Settings->EdgeLength = 50.0;

		UPCGDynamicMeshData* Input = MakeBox(/*Steps=*/4);
		const int32 NumInputTriangles = GetNumTriangles(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Simplify to an edge length outputs one mesh", Output);
		UTEST_TRUE("Simplify to an edge length longer than the input edges removes triangles", GetNumTriangles(Output) < NumInputTriangles);
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::ClusterEdgeLength;
		Settings->EdgeLength = 50.0;

		UPCGDynamicMeshData* Input = MakeBox(/*Steps=*/4);
		const int32 NumInputTriangles = GetNumTriangles(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Cluster simplify outputs one mesh", Output);
		UTEST_TRUE("Cluster simplify to an edge length longer than the input edges removes triangles", GetNumTriangles(Output) < NumInputTriangles);
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::Planar;

		UPCGDynamicMeshData* Input = MakeBox(/*Steps=*/4);
		const int32 NumInputTriangles = GetNumTriangles(Input);
		const FBox InputBounds = GetBounds(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Planar simplify outputs one mesh", Output);
		UTEST_TRUE("Planar simplify removes triangles from the flat sides", GetNumTriangles(Output) < NumInputTriangles);
		UTEST_TRUE("Planar simplify keeps the shape", GetBounds(Output).Equals(InputBounds, UE_KINDA_SMALL_NUMBER));
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSimplifyMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSimplifyMeshSettings>(TestData);
		Settings->Mode = EPCGSimplifyMeshMode::PolyGroupTopology;

		UPCGDynamicMeshData* Input = MakeBox(/*Steps=*/4);
		const FBox InputBounds = GetBounds(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("PolyGroup Topology simplify outputs one mesh", Output);
		UTEST_EQUAL("PolyGroup Topology simplify reduces each box side to two triangles", GetNumTriangles(Output), 12);
		UTEST_TRUE("PolyGroup Topology simplify keeps the shape", GetBounds(Output).Equals(InputBounds, UE_KINDA_SMALL_NUMBER));
	}

	return true;
}

#endif // WITH_EDITOR
