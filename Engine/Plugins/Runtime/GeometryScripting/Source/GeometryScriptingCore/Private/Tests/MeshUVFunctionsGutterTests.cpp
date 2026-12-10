// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "GeometryScript/MeshUVFunctions.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

// Tests for UE-405300: GutterSize on the GeometryScript packing options must control the
// island padding used by RepackMeshUVs and LayoutMeshUVs. A larger gutter leaves more empty
// space between islands, so the summed UV-space area of the packed islands shrinks.
// Tests for UE-408691: bApplyGutterToAtlasBorder must also enforce the gutter between islands
// and the border of the unit square; by default islands can sit half a texel from the border.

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

// Distance from the nearest UV element to the border of the unit square, in UV units
double MinBorderClearance(UDynamicMesh* Mesh)
{
	using namespace UE::Geometry;

	double Clearance = TNumericLimits<double>::Max();
	Mesh->ProcessMesh([&Clearance](const FDynamicMesh3& ReadMesh)
	{
		const FDynamicMeshUVOverlay* const UVOverlay = ReadMesh.Attributes()->GetUVLayer(0);
		for (const int32 ElementID : UVOverlay->ElementIndicesItr())
		{
			const FVector2f UV = UVOverlay->GetElement(ElementID);
			Clearance = FMath::Min(Clearance, (double)FMath::Min(UV.X, UV.Y));
			Clearance = FMath::Min(Clearance, FMath::Min(1.0 - UV.X, 1.0 - UV.Y));
		}
	});
	return Clearance;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptRepackUVsGutterAtAtlasBorderTest,
	"GeometryScript.UVs.RepackMeshUVs.GutterAtAtlasBorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptRepackUVsGutterAtAtlasBorderTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVGutterTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	constexpr int32 Resolution = 128;
	constexpr float Gutter = 8.0f;

	FGeometryScriptRepackUVsOptions Options;
	Options.TargetImageWidth = Resolution;
	Options.GutterSize = Gutter;

	UDynamicMesh* const DefaultMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(DefaultMesh, 0, Options, Debug);

	Options.bApplyGutterToAtlasBorder = true;
	UDynamicMesh* const BorderGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(BorderGutterMesh, 0, Options, Debug);

	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);
	UTEST_TRUE("Packing produced UVs", SumUVArea(DefaultMesh) > 0 && SumUVArea(BorderGutterMesh) > 0);

	UTEST_TRUE("By default an island sits within a texel of the atlas border",
		Resolution * MinBorderClearance(DefaultMesh) < 1.0);
	UTEST_TRUE("With the border gutter, border clearance is at least the gutter",
		Resolution * MinBorderClearance(BorderGutterMesh) >= Gutter - 1e-3);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptLayoutUVsGutterAtAtlasBorderTest,
	"GeometryScript.UVs.LayoutMeshUVs.GutterAtAtlasBorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptLayoutUVsGutterAtAtlasBorderTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVGutterTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	constexpr int32 Resolution = 128;
	constexpr float Gutter = 8.0f;

	FGeometryScriptLayoutUVsOptions Options;
	Options.LayoutType = EGeometryScriptUVLayoutType::Repack;
	Options.TextureResolution = Resolution;
	Options.GutterSize = Gutter;

	UDynamicMesh* const DefaultMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::LayoutMeshUVs(
		DefaultMesh, 0, Options, FGeometryScriptMeshSelection(), Debug);

	Options.bApplyGutterToAtlasBorder = true;
	UDynamicMesh* const BorderGutterMesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::LayoutMeshUVs(
		BorderGutterMesh, 0, Options, FGeometryScriptMeshSelection(), Debug);

	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);
	UTEST_TRUE("Packing produced UVs", SumUVArea(DefaultMesh) > 0 && SumUVArea(BorderGutterMesh) > 0);

	UTEST_TRUE("By default an island sits within a texel of the atlas border",
		Resolution * MinBorderClearance(DefaultMesh) < 1.0);
	UTEST_TRUE("With the border gutter, border clearance is at least the gutter",
		Resolution * MinBorderClearance(BorderGutterMesh) >= Gutter - 1e-3);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptRepackUVsGutterAtAtlasBorderLowResolutionTest,
	"GeometryScript.UVs.RepackMeshUVs.GutterAtAtlasBorderLowResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptRepackUVsGutterAtAtlasBorderLowResolutionTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVGutterTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	// Below the 16-texel minimum packing resolution, the gutter must still be measured at the requested width
	constexpr int32 Resolution = 8;
	constexpr float Gutter = 0.75f;

	FGeometryScriptRepackUVsOptions Options;
	Options.TargetImageWidth = Resolution;
	Options.GutterSize = Gutter;
	Options.bApplyGutterToAtlasBorder = true;

	UDynamicMesh* const Mesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(Mesh, 0, Options, Debug);

	UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);
	UTEST_TRUE("Packing produced UVs", SumUVArea(Mesh) > 0);
	UTEST_TRUE("Border clearance is at least the gutter at the requested width",
		Resolution * MinBorderClearance(Mesh) >= Gutter - 1e-3);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptRepackUVsGutterAtAtlasBorderClampedTest,
	"GeometryScript.UVs.RepackMeshUVs.GutterAtAtlasBorderClamped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptRepackUVsGutterAtAtlasBorderClampedTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVGutterTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	// The packer caps the gutter at an eighth of the resolution; exceeding it must be reported
	FGeometryScriptRepackUVsOptions Options;
	Options.TargetImageWidth = 8;
	Options.GutterSize = 1.5f;
	Options.bApplyGutterToAtlasBorder = true;

	// at the 16-texel packing resolution the gutter rescales to 3 texels, past the cap of 2
	AddExpectedMessage(TEXT("GutterSize 3.000000 too large"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("RepackMeshUVs: GutterSize exceeds the maximum"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	UDynamicMesh* const Mesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(Mesh, 0, Options, Debug);

	UTEST_TRUE("A warning was reported for the clamped gutter", Debug->Messages.Num() > 0);
	if (Debug->Messages.Num() > 0)
	{
		UTEST_EQUAL("The message is a warning", Debug->Messages[0].MessageType, EGeometryScriptDebugMessageType::WarningMessage);
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptLayoutUVsGutterAtAtlasBorderClampedTest,
	"GeometryScript.UVs.LayoutMeshUVs.GutterAtAtlasBorderClamped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptLayoutUVsGutterAtAtlasBorderClampedTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVGutterTestLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	// The packer caps the gutter at an eighth of the resolution; exceeding it must be reported
	FGeometryScriptLayoutUVsOptions Options;
	Options.LayoutType = EGeometryScriptUVLayoutType::Repack;
	Options.TextureResolution = 128;
	Options.GutterSize = 32.0f;
	Options.bApplyGutterToAtlasBorder = true;

	AddExpectedMessage(TEXT("GutterSize 32.000000 too large"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("LayoutMeshUVs: GutterSize exceeds the maximum"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	UDynamicMesh* const Mesh = MakeBoxMesh();
	UGeometryScriptLibrary_MeshUVFunctions::LayoutMeshUVs(Mesh, 0, Options, FGeometryScriptMeshSelection(), Debug);

	UTEST_TRUE("A warning was reported for the clamped gutter", Debug->Messages.Num() > 0);
	if (Debug->Messages.Num() > 0)
	{
		UTEST_EQUAL("The message is a warning", Debug->Messages[0].MessageType, EGeometryScriptDebugMessageType::WarningMessage);
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPatchBuilderPackFailedWarningTest,
	"GeometryScript.UVs.AutoGeneratePatchBuilderMeshUVs.PackFailedWarning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPatchBuilderPackFailedWarningTest::RunTest(const FString& Parameters)
{
	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();

	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendSphereLatLong(
		Mesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, 50, 32, 32);

	// Too many unmerged patches to pack at the smallest packing resolution
	FGeometryScriptPatchBuilderOptions Options;
	Options.InitialPatchCount = 1000;
	Options.MinPatchSize = 1;
	Options.PatchMergingMetricThresh = 0.001f;
	Options.PatchMergingAngleThresh = 0.0f;
	Options.PackingOptions.TargetImageWidth = 16;

	AddExpectedMessage(TEXT("AutoGeneratePatchBuilderMeshUVs: Failed to pack UV islands"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	UGeometryScriptLibrary_MeshUVFunctions::AutoGeneratePatchBuilderMeshUVs(Mesh, 0, Options, Debug);

	UTEST_EQUAL("One message was reported", Debug->Messages.Num(), 1);
	const FGeometryScriptDebugMessage& Message = Debug->Messages[0];
	UTEST_EQUAL("The message is a warning", Message.MessageType, EGeometryScriptDebugMessageType::WarningMessage);
	UTEST_TRUE("The message names the packing failure", Message.Message.ToString().Contains(TEXT("Failed to pack UV islands")));

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptLayoutUVsFailedWarningTest,
	"GeometryScript.UVs.LayoutMeshUVs.FailedWarning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptLayoutUVsFailedWarningTest::RunTest(const FString& Parameters)
{
	// Unpacked sphere with too many islands to lay out at the smallest packing resolution
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendSphereLatLong(
		Mesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, 50, 32, 32);
	FGeometryScriptPatchBuilderOptions PatchOptions;
	PatchOptions.InitialPatchCount = 1000;
	PatchOptions.MinPatchSize = 1;
	PatchOptions.PatchMergingMetricThresh = 0.001f;
	PatchOptions.PatchMergingAngleThresh = 0.0f;
	PatchOptions.bAutoPack = false;
	UGeometryScriptDebug* const PatchDebug = NewObject<UGeometryScriptDebug>();
	UGeometryScriptLibrary_MeshUVFunctions::AutoGeneratePatchBuilderMeshUVs(Mesh, 0, PatchOptions, PatchDebug);
	UTEST_EQUAL("The unpacked unwrap reports no messages", PatchDebug->Messages.Num(), 0);

	struct FLayoutCase
	{
		EGeometryScriptUVLayoutType LayoutType;
		const TCHAR* ExpectedText;
	};
	const FLayoutCase LayoutCases[] = {
		{ EGeometryScriptUVLayoutType::Repack, TEXT("LayoutMeshUVs: Failed to pack UV islands") },
		{ EGeometryScriptUVLayoutType::Normalize, TEXT("LayoutMeshUVs: Failed to normalize UV islands") },
	};
	for (const FLayoutCase& LayoutCase : LayoutCases)
	{
		FGeometryScriptLayoutUVsOptions Options;
		Options.LayoutType = LayoutCase.LayoutType;
		Options.TextureResolution = 16;

		AddExpectedMessage(LayoutCase.ExpectedText, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
		UGeometryScriptLibrary_MeshUVFunctions::LayoutMeshUVs(Mesh, 0, Options, FGeometryScriptMeshSelection(), Debug);

		UTEST_EQUAL("One message was reported", Debug->Messages.Num(), 1);
		const FGeometryScriptDebugMessage& Message = Debug->Messages[0];
		UTEST_EQUAL("The message is a warning", Message.MessageType, EGeometryScriptDebugMessageType::WarningMessage);
		UTEST_TRUE("The message names the failed layout", Message.Message.ToString().Contains(LayoutCase.ExpectedText));
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptLayoutUVsUDIMFailedWarningTest,
	"GeometryScript.UVs.LayoutMeshUVs.UDIMFailedWarning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptLayoutUVsUDIMFailedWarningTest::RunTest(const FString& Parameters)
{
	// Two copies of a many-island sphere, packed into UDIM tiles 1001 and 1002
	UDynamicMesh* SphereMeshes[2];
	for (UDynamicMesh*& SphereMesh : SphereMeshes)
	{
		SphereMesh = NewObject<UDynamicMesh>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendSphereLatLong(
			SphereMesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, 50, 32, 32);
		FGeometryScriptPatchBuilderOptions PatchOptions;
		PatchOptions.InitialPatchCount = 1000;
		PatchOptions.MinPatchSize = 1;
		PatchOptions.PatchMergingMetricThresh = 0.001f;
		PatchOptions.PatchMergingAngleThresh = 0.0f;
		PatchOptions.PackingOptions.TargetImageWidth = 4096;
		UGeometryScriptDebug* const PatchDebug = NewObject<UGeometryScriptDebug>();
		UGeometryScriptLibrary_MeshUVFunctions::AutoGeneratePatchBuilderMeshUVs(SphereMesh, 0, PatchOptions, PatchDebug);
		UTEST_EQUAL("The unwrap reports no messages", PatchDebug->Messages.Num(), 0);
	}
	UGeometryScriptLibrary_MeshUVFunctions::TranslateMeshUVs(SphereMeshes[1], 0, FVector2D(1, 0), FGeometryScriptMeshSelection());
	UDynamicMesh* const Mesh = SphereMeshes[0];
	UGeometryScriptLibrary_MeshBasicEditFunctions::AppendMesh(Mesh, SphereMeshes[1], FTransform::Identity);

	// Both tiles have too many islands to pack, but the failure is reported once
	FGeometryScriptLayoutUVsOptions Options;
	Options.LayoutType = EGeometryScriptUVLayoutType::Repack;
	Options.TextureResolution = 16;
	Options.bEnableUDIMLayout = true;

	AddExpectedMessage(TEXT("LayoutMeshUVs: Failed to pack UV islands"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UGeometryScriptLibrary_MeshUVFunctions::LayoutMeshUVs(Mesh, 0, Options, FGeometryScriptMeshSelection(), Debug);

	UTEST_EQUAL("One message was reported", Debug->Messages.Num(), 1);
	UTEST_TRUE("The message names the packing failure",
		Debug->Messages[0].Message.ToString().Contains(TEXT("LayoutMeshUVs: Failed to pack UV islands")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
