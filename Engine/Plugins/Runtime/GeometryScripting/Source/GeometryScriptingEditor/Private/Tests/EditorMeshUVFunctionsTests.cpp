// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/EditorMeshUVFunctions.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Misc/AutomationTest.h"
#include "ParameterizationOps/ParameterizeMeshOp.h"
#include "UDynamicMesh.h"

// Tests for UE-407030: AutoGenerateUVAtlasMeshUVs exposes the AutoUV tool's UVAtlas
// unwrap backend to scripting.

namespace UE::GeometryScriptTests::UVAtlasTestLocals
{

UDynamicMesh* MakeBoxMesh()
{
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		Mesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100, 100, 100);
	return Mesh;
}

double SumUVArea(UDynamicMesh* Mesh, int32& NumUnsetTrianglesOut)
{
	using namespace UE::Geometry;

	double Area = 0;
	int32 NumUnsetTriangles = 0;
	Mesh->ProcessMesh([&Area, &NumUnsetTriangles](const FDynamicMesh3& ReadMesh)
	{
		const FDynamicMeshUVOverlay* const UVOverlay = ReadMesh.Attributes()->GetUVLayer(0);
		for (const int32 TriangleID : ReadMesh.TriangleIndicesItr())
		{
			if (UVOverlay->IsSetTriangle(TriangleID))
			{
				FVector2f UV0, UV1, UV2;
				UVOverlay->GetTriElements(TriangleID, UV0, UV1, UV2);
				Area += 0.5 * FMath::Abs(FVector2f::CrossProduct(UV1 - UV0, UV2 - UV0));
			}
			else
			{
				NumUnsetTriangles++;
			}
		}
	});
	NumUnsetTrianglesOut = NumUnsetTriangles;
	return Area;
}

} // namespace UE::GeometryScriptTests::UVAtlasTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptAutoGenerateUVAtlasMeshUVsBoxTest,
	"GeometryScript.UVs.AutoGenerateUVAtlasMeshUVs.Box",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptAutoGenerateUVAtlasMeshUVsBoxTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVAtlasTestLocals;

	if (UE::Geometry::FParameterizeMeshOp::IsUVAtlasAvailable() == false)
	{
		AddInfo(TEXT("UVAtlas is not available on this platform, skipping"));
		return true;
	}

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	FGeometryScriptUVAtlasOptions Options;

	UDynamicMesh* const Mesh = MakeBoxMesh();
	UGeometryScriptLibrary_EditorMeshUVFunctions::AutoGenerateUVAtlasMeshUVs(Mesh, 0, Options, Debug);
	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);

	int32 NumUnsetTriangles = 0;
	const double UVArea = SumUVArea(Mesh, NumUnsetTriangles);
	UTEST_EQUAL("Every triangle was assigned UVs", NumUnsetTriangles, 0);
	UTEST_TRUE("UV generation produced islands with positive area", UVArea > 0);

	// UVAtlas packs its result into the unit square
	Mesh->ProcessMesh([this](const UE::Geometry::FDynamicMesh3& ReadMesh)
	{
		const UE::Geometry::FDynamicMeshUVOverlay* const UVOverlay = ReadMesh.Attributes()->GetUVLayer(0);
		for (const int32 ElementID : UVOverlay->ElementIndicesItr())
		{
			const FVector2f UV = UVOverlay->GetElement(ElementID);
			TestTrue(TEXT("UV element is packed into the unit square"),
				UV.X >= -0.01f && UV.X <= 1.01f && UV.Y >= -0.01f && UV.Y <= 1.01f);
		}
	});

	// Constraining islands to the box's per-face PolyGroups also succeeds
	Options.bRespectInputGroups = true;
	UDynamicMesh* const GroupedMesh = MakeBoxMesh();
	UGeometryScriptLibrary_EditorMeshUVFunctions::AutoGenerateUVAtlasMeshUVs(GroupedMesh, 0, Options, Debug);
	UTEST_EQUAL("Group-constrained run reported no errors", Debug->Messages.Num(), 0);
	const double GroupedUVArea = SumUVArea(GroupedMesh, NumUnsetTriangles);
	UTEST_EQUAL("Group-constrained run assigned UVs to every triangle", NumUnsetTriangles, 0);
	UTEST_TRUE("Group-constrained run produced islands with positive area", GroupedUVArea > 0);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptAutoGenerateUVAtlasMeshUVsErrorsTest,
	"GeometryScript.UVs.AutoGenerateUVAtlasMeshUVs.Errors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptAutoGenerateUVAtlasMeshUVsErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVAtlasTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	FGeometryScriptUVAtlasOptions Options;

	// A null mesh is an error
	AddExpectedError(TEXT("AutoGenerateUVAtlasMeshUVs: TargetMesh is Null"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_EditorMeshUVFunctions::AutoGenerateUVAtlasMeshUVs(nullptr, 0, Options, Debug);
	UTEST_EQUAL("Null mesh appended one error", Debug->Messages.Num(), 1);

	if (UE::Geometry::FParameterizeMeshOp::IsUVAtlasAvailable() == false)
	{
		// Where UVAtlas is not compiled in, the function fails instead of silently
		// falling back to XAtlas like the underlying op does
		AddExpectedError(TEXT("AutoGenerateUVAtlasMeshUVs: UVAtlas is not available on this platform"), EAutomationExpectedErrorFlags::Contains, 1);
		UGeometryScriptLibrary_EditorMeshUVFunctions::AutoGenerateUVAtlasMeshUVs(MakeBoxMesh(), 0, Options, Debug);
		UTEST_EQUAL("Unavailable platform appended one error", Debug->Messages.Num(), 2);
		return true;
	}

	// A UV channel that does not exist is an error
	AddExpectedError(TEXT("AutoGenerateUVAtlasMeshUVs: UVSetIndex does not exist on TargetMesh"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_EditorMeshUVFunctions::AutoGenerateUVAtlasMeshUVs(MakeBoxMesh(), 7, Options, Debug);
	UTEST_EQUAL("Invalid UV channel appended one error", Debug->Messages.Num(), 2);

	// A missing PolyGroup layer is an error, but UVs are still generated without the
	// group constraint, matching AutoGeneratePatchBuilderMeshUVs
	Options.bRespectInputGroups = true;
	Options.GroupLayer.bDefaultLayer = false;
	Options.GroupLayer.ExtendedLayerIndex = 3;
	AddExpectedError(TEXT("AutoGenerateUVAtlasMeshUVs: Requested PolyGroup Layer does not exist"), EAutomationExpectedErrorFlags::Contains, 1);
	UDynamicMesh* const Mesh = MakeBoxMesh();
	UGeometryScriptLibrary_EditorMeshUVFunctions::AutoGenerateUVAtlasMeshUVs(Mesh, 0, Options, Debug);
	UTEST_EQUAL("Missing group layer appended one error", Debug->Messages.Num(), 3);
	int32 NumUnsetTriangles = 0;
	const double UVArea = SumUVArea(Mesh, NumUnsetTriangles);
	UTEST_EQUAL("UVs were still generated without the group constraint", NumUnsetTriangles, 0);
	UTEST_TRUE("Unconstrained islands have positive area", UVArea > 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
