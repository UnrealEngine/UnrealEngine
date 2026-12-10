// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheInstances.h"
#include "InstanceLODOverrideDefinitions.h"

namespace UE::SkinningInstanceLODTests
{
	using namespace UE::SkinningCache;

	static float RadiusSquaredForScreenSize(float ScreenSize)
	{
		return FMath::Square(ScreenSize * 0.5f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningInstanceRasterLODTest,
	"System.Renderer.SkinningCache.InstanceLOD.RasterLODRule",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningInstanceRasterLODTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningInstanceLODTests;

	const TArray<float> ScreenSizes = { 1.0f, 0.5f, 0.25f, 0.125f };
	const TArray<float> Hysteresis = { 0.0f, 0.02f, 0.02f, 0.02f };

	UE::SkinningCache::LODSelection::FRasterLODRules Rules;
	Rules.ScreenSizes = ScreenSizes;
	Rules.Hysteresis = Hysteresis;
	Rules.MaxLOD = 3;

	TestEqual(TEXT("Thresholds: between LOD 1 and LOD 2"), UE::SkinningCache::LODSelection::SelectRasterLOD(RadiusSquaredForScreenSize(0.3f), Rules, INDEX_NONE), 1);
	TestEqual(TEXT("Unknown current LOD: no hysteresis toward finer"), UE::SkinningCache::LODSelection::SelectRasterLOD(RadiusSquaredForScreenSize(0.26f), Rules, INDEX_NONE), 1);
	TestEqual(TEXT("Hysteresis: coarser current LOD stays in the band"), UE::SkinningCache::LODSelection::SelectRasterLOD(RadiusSquaredForScreenSize(0.26f), Rules, 2), 2);
	TestEqual(TEXT("Hysteresis: past the band switches finer"), UE::SkinningCache::LODSelection::SelectRasterLOD(RadiusSquaredForScreenSize(0.28f), Rules, 2), 1);
	TestEqual(TEXT("Hysteresis reference is the rendered LOD (after bias)"), UE::SkinningCache::LODSelection::SelectRasterLOD(RadiusSquaredForScreenSize(0.26f), Rules, 3), 2);

	UE::SkinningCache::LODSelection::FRasterLODRules Biased = Rules;
	Biased.LODBias = 1;
	TestEqual(TEXT("Bias shifts coarser"), UE::SkinningCache::LODSelection::SelectRasterLOD(RadiusSquaredForScreenSize(0.3f), Biased, INDEX_NONE), 2);
	TestEqual(TEXT("Bias clamps at the coarsest LOD"), UE::SkinningCache::LODSelection::SelectRasterLOD(0.0f, Biased, INDEX_NONE), 3);

	UE::SkinningCache::LODSelection::FRasterLODRules Clamped = Rules;
	Clamped.MinLOD = 2;
	TestEqual(TEXT("Minimum LOD (component or first resident) clamps finer LODs"), UE::SkinningCache::LODSelection::SelectRasterLOD(RadiusSquaredForScreenSize(2.0f), Clamped, INDEX_NONE), 2);

	UE::SkinningCache::LODSelection::FRasterLODRules Single = Rules;
	Single.ScreenSizes = MakeArrayView(ScreenSizes).Left(1);
	Single.Hysteresis = MakeArrayView(Hysteresis).Left(1);
	Single.MaxLOD = 0;
	TestEqual(TEXT("Single LOD"), UE::SkinningCache::LODSelection::SelectRasterLOD(0.0f, Single, INDEX_NONE), 0);

	TestEqual(TEXT("View without LOD selection keeps LOD 0"), UE::SkinningCache::LODSelection::SelectRasterLOD(MAX_flt, Rules, 3), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningInstanceLODSphereTest,
	"System.Renderer.SkinningCache.InstanceLOD.Sphere",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningInstanceLODSphereTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningInstanceLODTests;

	const FVector3f LocalCenter(0.0f, 0.0f, 90.0f);
	const FVector3f LocalExtent(40.0f, 40.0f, 90.0f);
	const float ExpectedRadius = LocalExtent.Size();

	const UE::SkinningCache::Views::FInstanceLODSphere Identity = UE::SkinningCache::Views::MakeInstanceLODSphere(FMatrix::Identity, LocalCenter, LocalExtent);
	TestTrue(TEXT("Identity: center"), Identity.Center.Equals(FVector(LocalCenter), 1e-3));
	TestTrue(TEXT("Identity: radius = |extent|"), FMath::IsNearlyEqual(Identity.Radius, ExpectedRadius, 1e-3f));

	const FMatrix Rotated = FTransform(FRotator(0.0, 37.0, 0.0), FVector(1000.0, -500.0, 0.0)).ToMatrixWithScale();
	const UE::SkinningCache::Views::FInstanceLODSphere Yawed = UE::SkinningCache::Views::MakeInstanceLODSphere(Rotated, LocalCenter, LocalExtent);
	TestTrue(TEXT("Rotation does not change the radius"), FMath::IsNearlyEqual(Yawed.Radius, ExpectedRadius, 1e-2f));
	TestTrue(TEXT("Translation moves the center"), Yawed.Center.Equals(FVector(1000.0, -500.0, 90.0), 1e-2));

	const FMatrix Scaled = FTransform(FRotator::ZeroRotator, FVector::ZeroVector, FVector(2.0, 1.0, 1.0)).ToMatrixWithScale();
	const UE::SkinningCache::Views::FInstanceLODSphere Stretched = UE::SkinningCache::Views::MakeInstanceLODSphere(Scaled, LocalCenter, LocalExtent);
	TestTrue(TEXT("Non-uniform scale scales the extent per axis"), FMath::IsNearlyEqual(Stretched.Radius, FVector3f(80.0f, 40.0f, 90.0f).Size(), 1e-2f));

	TestEqual(TEXT("State word: LOD in the top bits"), FSkinningCacheInstances::PackState(5) >> INSTANCE_LOD_OVERRIDE_LOD_SHIFT, 5u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheInstanceRangesTest,
	"System.Renderer.SkinningCache.InstanceRanges",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheInstanceRangesTest::RunTest(const FString& Parameters)
{
	using FInstanceRange = UE::SkinningCache::FInstanceRange;

	FSkinningCacheInstances Instances;
	FInstanceRange A;
	FInstanceRange B;
	Instances.ResizeRange(A, 4, 2);
	Instances.ResizeRange(B, 3, 1);
	TestTrue(TEXT("Ranges do not overlap"), A.FirstInstance + A.NumInstances <= B.FirstInstance || B.FirstInstance + B.NumInstances <= A.FirstInstance);
	TestTrue(TEXT("New instances start at the initial LOD, visible"), Instances.GetInstances(A)[3].LODIndex == 2 && Instances.GetInstances(A)[3].bIsVisible);
	TestTrue(TEXT("A later change has a later layout generation"), B.LayoutGeneration > A.LayoutGeneration);

	// History survives a resize; the range's generation moves, the other range's does not.
	const FSkinningCacheInstances::FSceneInstances SceneInstances{ .FirstInstanceId = 0, .NumInstances = A.NumInstances };
	Instances.PublishStates(0, A, SceneInstances);
	const_cast<FSkinningCacheInstances::FInstance&>(Instances.GetInstances(A)[1]).LODIndex = 0;
	const uint32 GenerationB = B.LayoutGeneration;
	Instances.ResizeRange(A, 6, 3);
	TestEqual(TEXT("Kept instances keep their LOD history"), int32(Instances.GetInstances(A)[1].LODIndex), 0);
	TestEqual(TEXT("Added instances start at the initial LOD"), int32(Instances.GetInstances(A)[5].LODIndex), 3);
	TestTrue(TEXT("Only the resized range changes generation"), A.LayoutGeneration > GenerationB && B.LayoutGeneration == GenerationB);

	Instances.FreeRange(B);
	FInstanceRange C;
	Instances.ResizeRange(C, 2, 0);
	TestTrue(TEXT("A freed range is reused"), B.NumInstances == 0 && C.FirstInstance + C.NumInstances <= A.FirstInstance);

	// Without instance data the instances keep their LODs; selection still reports the LODs each primitive uses.
	FInstanceRange Empty;
	TArray<FSkinningCacheInstances::FSelection> Selections;
	Selections.Add({ .Range = &A, .PrimitiveIndex = 1, .SelectableLODs = UE::SkinningCache::FLODRange{ 0, 3 } });
	Selections.Add({ .Range = &C, .PrimitiveIndex = 2, .SelectableLODs = UE::SkinningCache::FLODRange{ 0, 3 } });
	Selections.Add({ .Range = &Empty, .PrimitiveIndex = 3, .SelectableLODs = UE::SkinningCache::FLODRange{ 0, 3 } });
	const int32 LODBias = 0;
	ENQUEUE_RENDER_COMMAND(SkinningCacheInstanceRangesTest)([&Instances, &Selections, LODBias](FRHICommandListImmediate&)
	{
		Instances.SelectLODs({}, LODBias, Selections, [](int32 PrimitiveIndex) -> const FInstanceSceneDataBuffers* { return nullptr; });
	});
	FlushRenderingCommands();
	TestTrue(TEXT("Used LODs of a primitive with kept LODs 2, 0 and 3"), Selections[0].UsedLODs.Min == 0 && Selections[0].UsedLODs.Max == 3);
	TestTrue(TEXT("Used LODs of a primitive at one LOD"), Selections[1].UsedLODs.Min == 0 && Selections[1].UsedLODs.Max == 0);
	TestTrue(TEXT("No instances: no used LODs"), Selections[2].UsedLODs.Min > Selections[2].UsedLODs.Max);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
