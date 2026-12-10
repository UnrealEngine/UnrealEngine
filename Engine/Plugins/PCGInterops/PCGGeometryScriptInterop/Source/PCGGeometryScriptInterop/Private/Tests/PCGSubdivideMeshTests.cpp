// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGSubdivideMesh.h"
#include "Tests/PCGDynamicMeshTestHelpers.h"
#include "Tests/PCGTestsCommon.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSubdivideMeshTest, FPCGTestBaseClass, "Plugins.PCG.GeometryScriptInterop.SubdivideMesh", PCGTestsCommon::TestFlags)

bool FPCGSubdivideMeshTest::RunTest(const FString& Parameters)
{
	using namespace PCGDynamicMeshTestHelpers;

	for (const EPCGSubdivideMeshMode Mode : { EPCGSubdivideMeshMode::Uniform, EPCGSubdivideMeshMode::Smooth })
	{
		PCGTestsCommon::FTestData TestData;
		UPCGSubdivideMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSubdivideMeshSettings>(TestData);
		Settings->Mode = Mode;
		Settings->TessellationLevel = 2;

		UPCGDynamicMeshData* Input = MakeBox();
		const int32 NumInputTriangles = GetNumTriangles(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Subdivide outputs one mesh", Output);
		UTEST_EQUAL("Level 2 turns each triangle into nine", GetNumTriangles(Output), NumInputTriangles * 9);
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSubdivideMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSubdivideMeshSettings>(TestData);
		Settings->TessellationLevel = MAX_int32;

		UPCGDynamicMeshData* Input = MakeBox();
		const int32 NumInputTriangles = GetNumTriangles(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Subdivide above the maximum level outputs one mesh", Output);
		UTEST_EQUAL("Subdivide above the maximum level is clamped to level 8", GetNumTriangles(Output), NumInputTriangles * 81);
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPCGSubdivideMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGSubdivideMeshSettings>(TestData);
		Settings->TessellationLevel = -3;

		UPCGDynamicMeshData* Input = MakeBox();
		const int32 NumInputTriangles = GetNumTriangles(Input);

		const UPCGDynamicMeshData* Output = Run(TestData, Input);
		UTEST_NOT_NULL("Subdivide at a negative level outputs the mesh", Output);
		UTEST_EQUAL("Subdivide at a negative level leaves the mesh unchanged", GetNumTriangles(Output), NumInputTriangles);
	}

	return true;
}

#endif // WITH_EDITOR
