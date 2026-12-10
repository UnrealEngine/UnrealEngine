// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "GeometryScript/MeshRepairFunctions.h"
#include "GeometryScript/MeshSelectionFunctions.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

namespace UE::GeometryScriptTests::UVOverlapRepairLocals
{

using namespace UE::Geometry;

constexpr double SampleSpacing = 1.0 / 64.0;

// Flat 2x1 strip with one UV element per vertex. The second quad's far edge maps back onto the first quad,
// so the single UV island overlaps itself.
UDynamicMesh* MakeFoldedStrip()
{
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	Mesh->EditMesh([](FDynamicMesh3& EditMesh)
	{
		EditMesh.EnableAttributes();
		FDynamicMeshUVOverlay* const UVOverlay = EditMesh.Attributes()->GetUVLayer(0);

		const FVector3d Positions[6] = { { 0, 0, 0 }, { 100, 0, 0 }, { 200, 0, 0 }, { 0, 100, 0 }, { 100, 100, 0 }, { 200, 100, 0 } };
		const FVector2f UVs[6] = { { 0, 0 }, { 1, 0 }, { 0.5f, 0 }, { 0, 1 }, { 1, 1 }, { 0.5f, 1 } };
		for (int32 VertexIndex = 0; VertexIndex < 6; ++VertexIndex)
		{
			EditMesh.AppendVertex(Positions[VertexIndex]);
			UVOverlay->AppendElement(UVs[VertexIndex]);
		}

		const FIndex3i Triangles[4] = { { 0, 1, 4 }, { 0, 4, 3 }, { 1, 2, 5 }, { 1, 5, 4 } };
		for (const FIndex3i& Triangle : Triangles)
		{
			const int32 TriangleID = EditMesh.AppendTriangle(Triangle);
			UVOverlay->SetTriangle(TriangleID, Triangle);
		}
	});
	return Mesh;
}

// UV position of each triangle corner, in triangle order. Triangles without UVs are skipped.
TArray<FVector2f> GetCornerUVs(UDynamicMesh* Mesh)
{
	TArray<FVector2f> CornerUVs;
	Mesh->ProcessMesh([&CornerUVs](const FDynamicMesh3& ReadMesh)
	{
		const FDynamicMeshUVOverlay* const UVOverlay = ReadMesh.Attributes()->GetUVLayer(0);
		for (const int32 TriangleID : ReadMesh.TriangleIndicesItr())
		{
			if (!UVOverlay->IsSetTriangle(TriangleID))
			{
				continue;
			}
			FVector2f A, B, C;
			UVOverlay->GetTriElements(TriangleID, A, B, C);
			CornerUVs.Append({ A, B, C });
		}
	});
	return CornerUVs;
}

int32 CountSelfOverlappingIslands(UDynamicMesh* Mesh)
{
	TArray<FGeometryScriptIndexList> IslandTriangles;
	FGeometryScriptMeshSelection Selection;
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(Mesh, 0, IslandTriangles, Selection, SampleSpacing);
	return IslandTriangles.Num();
}

bool AllTrianglesHaveUVs(UDynamicMesh* Mesh)
{
	bool bAllSet = true;
	Mesh->ProcessMesh([&bAllSet](const FDynamicMesh3& ReadMesh)
	{
		const FDynamicMeshUVOverlay* const UVOverlay = ReadMesh.Attributes()->GetUVLayer(0);
		for (const int32 TriangleID : ReadMesh.TriangleIndicesItr())
		{
			bAllSet = bAllSet && UVOverlay->IsSetTriangle(TriangleID);
		}
	});
	return bAllSet;
}

} // namespace UE::GeometryScriptTests::UVOverlapRepairLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptFindSelfOverlappingUVIslandsTest,
	"GeometryScript.MeshRepair.UVSelfOverlap.Find",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptFindSelfOverlappingUVIslandsTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVOverlapRepairLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	TArray<FGeometryScriptIndexList> IslandTriangles;
	FGeometryScriptMeshSelection Selection;
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(MakeFoldedStrip(), 0, IslandTriangles, Selection, SampleSpacing, Debug);
	UTEST_EQUAL("No errors", Debug->Messages.Num(), 0);
	UTEST_EQUAL("The folded strip is one self-overlapping island", IslandTriangles.Num(), 1);
	TArray<int32> IslandIDs = *IslandTriangles[0].List;
	IslandIDs.Sort();
	UTEST_TRUE("The island has all four triangles", IslandIDs == TArray<int32>({ 0, 1, 2, 3 }));
	UTEST_EQUAL("Island lists hold triangle IDs", IslandTriangles[0].IndexType, EGeometryScriptIndexType::Triangle);
	UTEST_EQUAL("The selection has all four triangles", Selection.GetNumSelected(), 4);

	// Box primitive islands don't overlap themselves
	UDynamicMesh* const Box = NewObject<UDynamicMesh>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Box, FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100, 100, 100);
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(Box, 0, IslandTriangles, Selection, SampleSpacing, Debug);
	UTEST_EQUAL("No errors on the box", Debug->Messages.Num(), 0);
	UTEST_EQUAL("The box has no self-overlapping islands", IslandTriangles.Num(), 0);
	UTEST_TRUE("The box selection is empty", Selection.IsEmpty());
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptRepairSelfOverlappingUVIslandsSplitTest,
	"GeometryScript.MeshRepair.UVSelfOverlap.Split",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptRepairSelfOverlappingUVIslandsSplitTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVOverlapRepairLocals;

	UDynamicMesh* const Mesh = MakeFoldedStrip();
	const TArray<FVector2f> CornerUVsBefore = GetCornerUVs(Mesh);

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	FGeometryScriptUVOverlapRepairOptions Options;
	Options.Method = EGeometryScriptUVOverlapRepairMethod::Split;
	Options.SampleSpacing = SampleSpacing;
	int32 NumRepaired = 0;
	UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(Mesh, 0, Options, NumRepaired, Debug);
	UTEST_EQUAL("No errors", Debug->Messages.Num(), 0);
	UTEST_EQUAL("One island was split", NumRepaired, 1);
	UTEST_EQUAL("No island overlaps itself after splitting", CountSelfOverlappingIslands(Mesh), 0);
	UTEST_TRUE("Splitting doesn't move UVs", GetCornerUVs(Mesh) == CornerUVsBefore);

	// Nothing left to split
	UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(Mesh, 0, Options, NumRepaired, Debug);
	UTEST_EQUAL("A second split repairs nothing", NumRepaired, 0);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptRepairSelfOverlappingUVIslandsRecomputeTest,
	"GeometryScript.MeshRepair.UVSelfOverlap.Recompute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptRepairSelfOverlappingUVIslandsRecomputeTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVOverlapRepairLocals;

	for (const int32 GrowRings : { -1, 0, 2 })
	{
		UDynamicMesh* const Mesh = MakeFoldedStrip();
		const TArray<FVector2f> CornerUVsBefore = GetCornerUVs(Mesh);
		UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
		FGeometryScriptUVOverlapRepairOptions Options;
		Options.Method = EGeometryScriptUVOverlapRepairMethod::Recompute;
		Options.SampleSpacing = SampleSpacing;
		Options.GrowRings = GrowRings;
		int32 NumRepaired = 0;
		UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(Mesh, 0, Options, NumRepaired, Debug);
		UTEST_EQUAL(FString::Printf(TEXT("No errors (grow rings %d)"), GrowRings), Debug->Messages.Num(), 0);
		UTEST_TRUE(FString::Printf(TEXT("At least one region got new UVs (grow rings %d)"), GrowRings), NumRepaired >= 1);
		UTEST_EQUAL(FString::Printf(TEXT("No island overlaps itself after recomputing (grow rings %d)"), GrowRings), CountSelfOverlappingIslands(Mesh), 0);
		UTEST_EQUAL(FString::Printf(TEXT("Recomputing keeps the triangles (grow rings %d)"), GrowRings), Mesh->GetTriangleCount(), 4);
		UTEST_TRUE(FString::Printf(TEXT("Every triangle still has UVs (grow rings %d)"), GrowRings), AllTrianglesHaveUVs(Mesh));
		UTEST_TRUE(FString::Printf(TEXT("Recomputing moves UVs (grow rings %d)"), GrowRings), GetCornerUVs(Mesh) != CornerUVsBefore);
	}

	// Same input gives the same UVs
	FGeometryScriptUVOverlapRepairOptions Options;
	Options.Method = EGeometryScriptUVOverlapRepairMethod::Recompute;
	Options.SampleSpacing = SampleSpacing;
	int32 NumRepaired = 0;
	UDynamicMesh* const First = MakeFoldedStrip();
	UDynamicMesh* const Second = MakeFoldedStrip();
	UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(First, 0, Options, NumRepaired);
	UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(Second, 0, Options, NumRepaired);
	UTEST_TRUE("Recomputing is deterministic", GetCornerUVs(First) == GetCornerUVs(Second));
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptUVSelfOverlapInvalidInputTest,
	"GeometryScript.MeshRepair.UVSelfOverlap.InvalidInputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptUVSelfOverlapInvalidInputTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVOverlapRepairLocals;

	AddExpectedError(TEXT("TargetMesh is Null"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedError(TEXT("UVChannel does not exist on TargetMesh"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedError(TEXT("SampleSpacing must be positive"), EAutomationExpectedErrorFlags::Contains, 3);

	TArray<FGeometryScriptIndexList> IslandTriangles;
	FGeometryScriptMeshSelection Selection;
	FGeometryScriptUVOverlapRepairOptions Options;
	int32 NumRepaired = -1;

	UGeometryScriptDebug* const NullMeshDebug = NewObject<UGeometryScriptDebug>();
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(nullptr, 0, IslandTriangles, Selection, SampleSpacing, NullMeshDebug);
	UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(nullptr, 0, Options, NumRepaired, NullMeshDebug);
	UTEST_EQUAL("A null mesh reports an error from each call", NullMeshDebug->Messages.Num(), 2);
	UTEST_EQUAL("A null mesh repairs nothing", NumRepaired, 0);

	UDynamicMesh* const Mesh = MakeFoldedStrip();
	const TArray<FVector2f> CornerUVsBefore = GetCornerUVs(Mesh);

	// Fill the outputs first so the invalid calls must clear them
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(Mesh, 0, IslandTriangles, Selection, SampleSpacing);
	UTEST_EQUAL("A valid find fills the outputs", IslandTriangles.Num(), 1);
	UGeometryScriptLibrary_MeshSelectionFunctions::CreateSelectAllMeshSelection(Mesh, Selection, EGeometryScriptMeshSelectionType::Vertices);

	UGeometryScriptDebug* const ChannelDebug = NewObject<UGeometryScriptDebug>();
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(Mesh, 5, IslandTriangles, Selection, SampleSpacing, ChannelDebug);
	UTEST_EQUAL("A missing UV channel finds nothing", IslandTriangles.Num(), 0);
	UTEST_TRUE("A missing UV channel clears the selection", Selection.IsEmpty());
	UTEST_EQUAL("The cleared selection is a triangle selection", Selection.GetSelectionType(), EGeometryScriptMeshSelectionType::Triangles);
	NumRepaired = -1;
	UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(Mesh, 5, Options, NumRepaired, ChannelDebug);
	UTEST_EQUAL("A missing UV channel repairs nothing", NumRepaired, 0);
	UTEST_EQUAL("A missing UV channel reports an error from each call", ChannelDebug->Messages.Num(), 2);

	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(Mesh, 0, IslandTriangles, Selection, SampleSpacing);
	UTEST_EQUAL("A valid find refills the outputs", IslandTriangles.Num(), 1);

	UGeometryScriptDebug* const SpacingDebug = NewObject<UGeometryScriptDebug>();
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(Mesh, 0, IslandTriangles, Selection, 0.0, SpacingDebug);
	UTEST_EQUAL("Zero spacing finds nothing", IslandTriangles.Num(), 0);
	UTEST_TRUE("Zero spacing clears the selection", Selection.IsEmpty());
	Options.SampleSpacing = -1.0;
	NumRepaired = -1;
	UGeometryScriptLibrary_MeshRepairFunctions::RepairSelfOverlappingUVIslands(Mesh, 0, Options, NumRepaired, SpacingDebug);
	UTEST_EQUAL("Negative spacing repairs nothing", NumRepaired, 0);
	UGeometryScriptLibrary_MeshRepairFunctions::FindSelfOverlappingUVIslands(Mesh, 0, IslandTriangles, Selection, TNumericLimits<double>::Min() * 0.5, SpacingDebug);
	UTEST_EQUAL("Invalid spacing reports an error from each call", SpacingDebug->Messages.Num(), 3);

	for (const UGeometryScriptDebug* const Debug : { NullMeshDebug, ChannelDebug, SpacingDebug })
	{
		for (const FGeometryScriptDebugMessage& Message : Debug->Messages)
		{
			UTEST_TRUE("Each message is an InvalidInputs error", Message.MessageType == EGeometryScriptDebugMessageType::ErrorMessage
				&& Message.ErrorType == EGeometryScriptErrorType::InvalidInputs);
		}
	}

	UTEST_TRUE("Invalid inputs leave the UVs alone", GetCornerUVs(Mesh) == CornerUVsBefore);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
