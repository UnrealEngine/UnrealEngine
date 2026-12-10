// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGDynamicMeshSelection.h"
#include "Tests/PCGDynamicMeshTestHelpers.h"
#include "Tests/PCGTestsCommon.h"

#include "Data/PCGDynamicMeshData.h"
#include "UDynamicMesh.h"
#include "Algo/AllOf.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDynamicMeshSelectionTest, FPCGTestBaseClass, "Plugins.PCG.GeometryScriptInterop.Selection", PCGTestsCommon::TestFlags)

bool FPCGDynamicMeshSelectionTest::RunTest(const FString& Parameters)
{
	using namespace PCGDynamicMeshTestHelpers;
	using UE::Geometry::FDynamicMesh3;

	UPCGDynamicMeshData* Box = MakeBox();
	UDynamicMesh* Mesh = Box->GetMutableDynamicMesh();
	const FDynamicMesh3& BoxMesh = Mesh->GetMeshRef();

	auto TrianglesFacing = [&BoxMesh](const FVector& Direction) -> TArray<int32>
	{
		TArray<int32> Triangles;
		for (const int32 TriangleID : BoxMesh.TriangleIndicesItr())
		{
			if (BoxMesh.GetTriNormal(TriangleID).Dot(Direction) > 0.99)
			{
				Triangles.Add(TriangleID);
			}
		}
		return Triangles;
	};

	auto AllExcept = [&BoxMesh](const TArray<int32>& Excluded) -> TArray<int32>
	{
		TArray<int32> Triangles;
		for (const int32 TriangleID : BoxMesh.TriangleIndicesItr())
		{
			if (!Excluded.Contains(TriangleID))
			{
				Triangles.Add(TriangleID);
			}
		}
		return Triangles;
	};

	const TArray<int32> Top = TrianglesFacing(FVector::UpVector);
	const TArray<int32> Bottom = TrianglesFacing(FVector::DownVector);
	const TArray<int32> Front = TrianglesFacing(FVector::ForwardVector);
	UTEST_EQUAL("The box has two top triangles", Top.Num(), 2);
	UTEST_EQUAL("The box has two bottom triangles", Bottom.Num(), 2);
	UTEST_EQUAL("The box has two front triangles", Front.Num(), 2);

	TArray<int32> TopAndFront = Top;
	TopAndFront.Append(Front);
	TopAndFront.Sort();

	const int32 TopGroupID = BoxMesh.GetTriangleGroup(Top[0]);
	const int32 FrontGroupID = BoxMesh.GetTriangleGroup(Front[0]);
	UTEST_NOT_EQUAL("The top and the front are different PolyGroups", TopGroupID, FrontGroupID);

	// Give the top and the front their own materials, so that selecting a material is not the same as selecting everything.
	constexpr int32 TopMaterialID = 1;
	constexpr int32 FrontMaterialID = 2;
	Mesh->EditMesh([&Top, &Front](FDynamicMesh3& EditMesh)
	{
		EditMesh.EnableAttributes();
		EditMesh.Attributes()->EnableMaterialID();
		for (const int32 TriangleID : Top)
		{
			EditMesh.Attributes()->GetMaterialID()->SetValue(TriangleID, TopMaterialID);
		}
		for (const int32 TriangleID : Front)
		{
			EditMesh.Attributes()->GetMaterialID()->SetValue(TriangleID, FrontMaterialID);
		}
	});

	// The sorted triangles picked by a selection, or its edges when asked for them. Empty when nothing is selected.
	auto Select = [Mesh, &BoxMesh](const FPCGDynamicMeshSelection& Selection, EGeometryScriptIndexType IndexType = EGeometryScriptIndexType::Triangle) -> TArray<int32>
	{
		TArray<int32> Indices;
		FGeometryScriptMeshSelection MeshSelection;
		if (Selection.Select(Mesh, MeshSelection))
		{
			MeshSelection.ConvertToMeshIndexArray(BoxMesh, Indices, IndexType);
			Indices.Sort();
		}
		return Indices;
	};

	UTEST_EQUAL("All selects every triangle", Select({ .Mode = EPCGDynamicMeshSelectionMode::All }).Num(), BoxMesh.TriangleCount());
	UTEST_EQUAL("All ignores Invert", Select({ .Mode = EPCGDynamicMeshSelectionMode::All, .bInvert = true }).Num(), BoxMesh.TriangleCount());

	const FPCGDynamicMeshSelection Up = { .Mode = EPCGDynamicMeshSelectionMode::NormalDirection, .Normal = FVector::UpVector };
	UTEST_TRUE("Normal Direction up selects the top", Select(Up) == Top);
	UTEST_TRUE("Normal Direction with a cone just past 90 degrees adds the sides but not the bottom", Select({ .Mode = EPCGDynamicMeshSelectionMode::NormalDirection, .Normal = FVector::UpVector, .MaxAngle = 91.0 }) == AllExcept(Bottom));

	FPCGDynamicMeshSelection NotUp = Up;
	NotUp.bInvert = true;
	UTEST_TRUE("Inverting the top selects every other triangle", Select(NotUp) == AllExcept(Top));

	UTEST_TRUE("A PolyGroup ID selects its side", Select({ .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { TopGroupID } }) == Top);
	UTEST_TRUE("Several PolyGroup IDs select all their sides", Select({ .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { TopGroupID, FrontGroupID } }) == TopAndFront);
	UTEST_TRUE("Inverting PolyGroup IDs selects the other sides", Select({ .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { TopGroupID, FrontGroupID }, .bInvert = true }) == AllExcept(TopAndFront));
	UTEST_EQUAL("A PolyGroup ID that no triangle uses selects nothing", Select({ .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { 999 } }).Num(), 0);
	UTEST_EQUAL("Inverting an empty PolyGroup ID list selects every triangle", Select({ .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .bInvert = true }).Num(), BoxMesh.TriangleCount());

	UTEST_TRUE("A material ID selects its triangles", Select({ .Mode = EPCGDynamicMeshSelectionMode::MaterialIDs, .MaterialIDs = { TopMaterialID } }) == Top);
	UTEST_TRUE("Several material IDs select all their triangles", Select({ .Mode = EPCGDynamicMeshSelectionMode::MaterialIDs, .MaterialIDs = { TopMaterialID, FrontMaterialID } }) == TopAndFront);
	UTEST_TRUE("The default material ID selects the triangles that were not given another", Select({ .Mode = EPCGDynamicMeshSelectionMode::MaterialIDs, .MaterialIDs = { 0 } }) == AllExcept(TopAndFront));
	UTEST_EQUAL("A material ID that no triangle uses selects nothing", Select({ .Mode = EPCGDynamicMeshSelectionMode::MaterialIDs, .MaterialIDs = { 7 } }).Num(), 0);

	const FBox AroundBase(FVector(-100.0, -100.0, -1.0), FVector(100.0, 100.0, 1.0));
	UTEST_TRUE("A box around the base selects the bottom, whose triangles are the only ones fully inside", Select({ .Mode = EPCGDynamicMeshSelectionMode::Box, .Box = AroundBase }) == Bottom);
	UTEST_TRUE("Inverting the box selects every other triangle", Select({ .Mode = EPCGDynamicMeshSelectionMode::Box, .Box = AroundBase, .bInvert = true }) == AllExcept(Bottom));

	const TArray<int32> SharpEdges = Select({ .Mode = EPCGDynamicMeshSelectionMode::SharpEdges, .SharpEdgeAngle = 20.0 }, EGeometryScriptIndexType::Edge);
	UTEST_EQUAL("Sharp Edges selects the twelve box edges", SharpEdges.Num(), 12);
	UTEST_TRUE("Sharp Edges leaves out the diagonals inside each side", Algo::AllOf(SharpEdges, [&BoxMesh](int32 EdgeID)
	{
		const UE::Geometry::FIndex2i EdgeTriangles = BoxMesh.GetEdgeT(EdgeID);
		return BoxMesh.GetTriNormal(EdgeTriangles.A).Dot(BoxMesh.GetTriNormal(EdgeTriangles.B)) < 0.5;
	}));
	UTEST_TRUE("Sharp Edges ignores Invert", Select({ .Mode = EPCGDynamicMeshSelectionMode::SharpEdges, .SharpEdgeAngle = 20.0, .bInvert = true }, EGeometryScriptIndexType::Edge) == SharpEdges);
	UTEST_EQUAL("Sharp Edges above the box angle selects nothing", Select({ .Mode = EPCGDynamicMeshSelectionMode::SharpEdges, .SharpEdgeAngle = 120.0 }, EGeometryScriptIndexType::Edge).Num(), 0);

	AddExpectedError(TEXT("Invalid dynamic mesh selection mode"), EAutomationExpectedErrorFlags::Contains, 1);
	UTEST_EQUAL("An invalid mode selects nothing", Select({ .Mode = static_cast<EPCGDynamicMeshSelectionMode>(255) }).Num(), 0);

	return true;
}

#endif // WITH_EDITOR
