// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "GeometryScript/MeshUVFunctions.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

// Tests for UE-405300: GutterSize on the GeometryScript packing options must control the
// island padding used by RepackMeshUVs and LayoutMeshUVs. A larger gutter leaves more empty
// space between islands, so the summed UV-space area of the packed islands shrinks.

namespace UE::GeometryScriptTests::UVGutterTestLocals
{

UDynamicMesh* MakeBoxMesh()
{
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		Mesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100, 100, 100);
	return Mesh;
}

double SumUVArea(UDynamicMesh* Mesh)
{
	using namespace UE::Geometry;

	double Area = 0;
	Mesh->ProcessMesh([&Area](const FDynamicMesh3& ReadMesh)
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
		}
	});
	return Area;
}

} // namespace UE::GeometryScriptTests::UVGutterTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptRepackUVsGutterSizeTest,
	"GeometryScript.UVs.RepackMeshUVs.GutterSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptRepackUVsGutterSizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVGutterTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	FGeometryScriptRepackUVsOptions Options;
	Options.TargetImageWidth = 128;

	Options.GutterSize = 1.0f;
	UDynamicMesh* const SmallGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(SmallGutterMesh, 0, Options, Debug);

	Options.GutterSize = 16.0f;
	UDynamicMesh* const LargeGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(LargeGutterMesh, 0, Options, Debug);

	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);

	const double SmallGutterArea = SumUVArea(SmallGutterMesh);
	const double LargeGutterArea = SumUVArea(LargeGutterMesh);
	UTEST_TRUE("Packing produced UVs", SmallGutterArea > 0 && LargeGutterArea > 0);
	UTEST_TRUE("A larger gutter leaves more space between islands", LargeGutterArea < SmallGutterArea);

	// A negative gutter is clamped and still packs
	Options.GutterSize = -5.0f;
	UDynamicMesh* const NegativeGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(NegativeGutterMesh, 0, Options, Debug);
	UTEST_EQUAL("A negative gutter reports no errors", Debug->Messages.Num(), 0);
	UTEST_TRUE("A negative gutter still packs", SumUVArea(NegativeGutterMesh) > 0);

	// A gutter too large for the resolution is clamped with a warning and still packs
	AddExpectedMessage(TEXT("GutterSize 1000.000000 too large"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Options.GutterSize = 1000.0f;
	UDynamicMesh* const HugeGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(HugeGutterMesh, 0, Options, Debug);
	UTEST_EQUAL("A clamped huge gutter reports no errors", Debug->Messages.Num(), 0);
	UTEST_TRUE("A clamped huge gutter still packs", SumUVArea(HugeGutterMesh) > 0);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptLayoutUVsGutterSizeTest,
	"GeometryScript.UVs.LayoutMeshUVs.GutterSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptLayoutUVsGutterSizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVGutterTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	FGeometryScriptLayoutUVsOptions Options;
	Options.LayoutType = EGeometryScriptUVLayoutType::Repack;
	Options.TextureResolution = 128;

	Options.GutterSize = 1.0f;
	UDynamicMesh* const SmallGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::LayoutMeshUVs(
		SmallGutterMesh, 0, Options, FGeometryScriptMeshSelection(), Debug);

	Options.GutterSize = 16.0f;
	UDynamicMesh* const LargeGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::LayoutMeshUVs(
		LargeGutterMesh, 0, Options, FGeometryScriptMeshSelection(), Debug);

	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);

	const double SmallGutterArea = SumUVArea(SmallGutterMesh);
	const double LargeGutterArea = SumUVArea(LargeGutterMesh);
	UTEST_TRUE("Packing produced UVs", SmallGutterArea > 0 && LargeGutterArea > 0);
	UTEST_TRUE("A larger gutter leaves more space between islands", LargeGutterArea < SmallGutterArea);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
