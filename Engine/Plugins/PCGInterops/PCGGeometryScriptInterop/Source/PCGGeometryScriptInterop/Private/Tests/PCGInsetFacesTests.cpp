// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGInsetFaces.h"
#include "Tests/PCGDynamicMeshTestHelpers.h"
#include "Tests/PCGTestsCommon.h"

#include "Data/PCGDynamicMeshData.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGInsetFacesTest, FPCGTestBaseClass, "Plugins.PCG.GeometryScriptInterop.InsetFaces", PCGTestsCommon::TestFlags)

bool FPCGInsetFacesTest::RunTest(const FString& Parameters)
{
	using namespace PCGDynamicMeshTestHelpers;
	using UE::Geometry::FDynamicMesh3;

	struct FInsetResult
	{
		int32 NumTriangles = INDEX_NONE;
		FBox Bounds = FBox(ForceInit);
	};

	auto Inset = [](UPCGDynamicMeshData* Input, const FPCGDynamicMeshSelection& Selection, float Distance, EGeometryScriptPolyOperationArea AreaMode = EGeometryScriptPolyOperationArea::EntireSelection) -> FInsetResult
	{
		PCGTestsCommon::FTestData TestData;
		UPCGInsetFacesSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGInsetFacesSettings>(TestData);
		Settings->Selection = Selection;
		Settings->InsetOptions.Distance = Distance;
		Settings->InsetOptions.AreaMode = AreaMode;

		FInsetResult Result;
		if (const UPCGDynamicMeshData* Output = Run(TestData, Input))
		{
			Result.NumTriangles = GetNumTriangles(Output);
			Result.Bounds = GetBounds(Output);
		}
		return Result;
	};

	auto TrianglesFacing = [](const UPCGDynamicMeshData* Data, const FVector& Direction) -> TArray<int32>
	{
		const FDynamicMesh3& Mesh = Data->GetDynamicMesh()->GetMeshRef();
		TArray<int32> Triangles;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Mesh.GetTriNormal(TriangleID).Dot(Direction) > 0.99)
			{
				Triangles.Add(TriangleID);
			}
		}
		return Triangles;
	};

	const UPCGDynamicMeshData* Box = MakeBox();
	const FDynamicMesh3& BoxMesh = Box->GetDynamicMesh()->GetMeshRef();
	const int32 NumBoxTriangles = GetNumTriangles(Box);
	const FBox BoxBounds = GetBounds(Box);
	const TArray<int32> Top = TrianglesFacing(Box, FVector::UpVector);
	const TArray<int32> Front = TrianglesFacing(Box, FVector::ForwardVector);
	UTEST_EQUAL("The box has two top triangles", Top.Num(), 2);
	UTEST_EQUAL("The box has two front triangles", Front.Num(), 2);
	const int32 TopGroupID = BoxMesh.GetTriangleGroup(Top[0]);
	const int32 FrontGroupID = BoxMesh.GetTriangleGroup(Front[0]);

	// Insetting a region adds a band of two triangles along each edge of its border.
	constexpr int32 NumSideBandTriangles = 4 * 2;

	// A box whose top has its own material, so that selecting the material is not the same as selecting everything.
	constexpr int32 TopMaterialID = 1;
	UPCGDynamicMeshData* BoxWithTopMaterial = MakeBox();
	BoxWithTopMaterial->GetMutableDynamicMesh()->EditMesh([&Top](FDynamicMesh3& EditMesh)
	{
		EditMesh.EnableAttributes();
		EditMesh.Attributes()->EnableMaterialID();
		for (const int32 TriangleID : Top)
		{
			EditMesh.Attributes()->GetMaterialID()->SetValue(TriangleID, TopMaterialID);
		}
	});

	// Every selection mode that picks one side of the box insets that side and nothing else.
	{
		const FInsetResult Result = Inset(MakeBox(), { .Mode = EPCGDynamicMeshSelectionMode::NormalDirection, .Normal = FVector::UpVector }, 10.0f);
		UTEST_EQUAL("Normal Direction insets the top", Result.NumTriangles, NumBoxTriangles + NumSideBandTriangles);
		UTEST_TRUE("An inset keeps the shape of the box", Result.Bounds.Equals(BoxBounds, UE_KINDA_SMALL_NUMBER));
	}

	{
		const FInsetResult Result = Inset(MakeBox(), { .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { TopGroupID } }, 10.0f);
		UTEST_EQUAL("PolyGroup IDs insets the listed side", Result.NumTriangles, NumBoxTriangles + NumSideBandTriangles);
	}

	{
		const FInsetResult Result = Inset(BoxWithTopMaterial, { .Mode = EPCGDynamicMeshSelectionMode::MaterialIDs, .MaterialIDs = { TopMaterialID } }, 10.0f);
		UTEST_EQUAL("Material IDs insets the triangles of the listed material", Result.NumTriangles, NumBoxTriangles + NumSideBandTriangles);
	}

	{
		const FBox AroundBase(FVector(-100.0, -100.0, -1.0), FVector(100.0, 100.0, 1.0));
		const FInsetResult Result = Inset(MakeBox(), { .Mode = EPCGDynamicMeshSelectionMode::Box, .Box = AroundBase }, 10.0f);
		UTEST_EQUAL("Box insets the bottom, whose triangles are the only ones fully inside", Result.NumTriangles, NumBoxTriangles + NumSideBandTriangles);
	}

	// All and Sharp Edges both end up with every triangle of the box. Per PolyGroup then insets each of the six sides on its own.
	{
		const FInsetResult Result = Inset(MakeBox(), { .Mode = EPCGDynamicMeshSelectionMode::All }, 10.0f, EGeometryScriptPolyOperationArea::PerPolygroup);
		UTEST_EQUAL("All insets every side", Result.NumTriangles, NumBoxTriangles + 6 * NumSideBandTriangles);
		UTEST_TRUE("Insetting every side keeps the shape of the box", Result.Bounds.Equals(BoxBounds, UE_KINDA_SMALL_NUMBER));
	}

	{
		const FInsetResult Result = Inset(MakeBox(), { .Mode = EPCGDynamicMeshSelectionMode::SharpEdges, .SharpEdgeAngle = 20.0 }, 10.0f, EGeometryScriptPolyOperationArea::PerPolygroup);
		UTEST_EQUAL("Sharp Edges insets the triangles on both sides of every box edge, which is every side", Result.NumTriangles, NumBoxTriangles + 6 * NumSideBandTriangles);
		UTEST_TRUE("Insetting every side from its edges keeps the shape of the box", Result.Bounds.Equals(BoxBounds, UE_KINDA_SMALL_NUMBER));
	}

	{
		const FInsetResult Result = Inset(MakeBox(), { .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { 999 } }, 10.0f);
		UTEST_EQUAL("An empty selection leaves the mesh unchanged", Result.NumTriangles, NumBoxTriangles);
	}

	// A negative distance outsets: the top grows past the sides of the box and stays at the same height.
	{
		const FInsetResult Result = Inset(MakeBox(), { .Mode = EPCGDynamicMeshSelectionMode::NormalDirection, .Normal = FVector::UpVector }, -10.0f);
		UTEST_EQUAL("An outset adds the same band as an inset", Result.NumTriangles, NumBoxTriangles + NumSideBandTriangles);
		UTEST_TRUE("An outset grows the top by the distance on every side", Result.Bounds.Equals(BoxBounds.ExpandBy(FVector(10.0, 10.0, 0.0)), UE_KINDA_SMALL_NUMBER));
	}

	// The area mode decides how the selected top and front are split into regions, each with its own band.
	const FPCGDynamicMeshSelection TopAndFront = { .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { TopGroupID, FrontGroupID } };
	UTEST_EQUAL("Entire Selection insets the two sides as one region with six border edges", Inset(MakeBox(), TopAndFront, 10.0f, EGeometryScriptPolyOperationArea::EntireSelection).NumTriangles, NumBoxTriangles + 6 * 2);
	UTEST_EQUAL("Per PolyGroup insets each side on its own", Inset(MakeBox(), TopAndFront, 10.0f, EGeometryScriptPolyOperationArea::PerPolygroup).NumTriangles, NumBoxTriangles + 2 * NumSideBandTriangles);
	UTEST_EQUAL("Per Triangle insets each of the four triangles on its own", Inset(MakeBox(), TopAndFront, 10.0f, EGeometryScriptPolyOperationArea::PerTriangle).NumTriangles, NumBoxTriangles + 4 * 3 * 2);

	return true;
}

#endif // WITH_EDITOR
