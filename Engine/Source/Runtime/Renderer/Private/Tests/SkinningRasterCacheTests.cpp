// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/SkinningCacheTypes.h"
#include "SkinningCacheDefinitions.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterEntrySkinTest,
	"System.Renderer.SkinningCache.Raster.EntrySkinRecords",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterEntrySkinTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	TestEqual(TEXT("Skinned by the previous plan: the current pose moves to the previous positions"), Layout::GetSkinRecordFlags(true, true), SKINNING_CACHE_RECORD_COPY_PREVIOUS);
	TestEqual(TEXT("New, held or compacted entry: the current pose is also the previous one (no motion)"), Layout::GetSkinRecordFlags(true, false), SKINNING_CACHE_RECORD_RESET_PREVIOUS);
	TestEqual(TEXT("Ray tracing entries have no previous positions"), Layout::GetSkinRecordFlags(false, true) | Layout::GetSkinRecordFlags(false, false), 0u);
	TestEqual(TEXT("Flags leave the slot readable"), (7u | Layout::GetSkinRecordFlags(true, false)) & SKINNING_CACHE_RECORD_SLOT_MASK, 7u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningLODTableLookupTest,
	"System.Renderer.SkinningCache.LODTableLookup",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningLODTableLookupTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	// LOD 1 has no table (creation pending).
	const TArray<int32> LODTablesByLOD = { 4, INDEX_NONE, 7, 9 };
	TestEqual(TEXT("An instance reads its LOD's table"), LODSelection::FindLODTableIndex(LODTablesByLOD, 2), 7);
	TestEqual(TEXT("A LOD without a table has no entry (reference pose), not another LOD's"), LODSelection::FindLODTableIndex(LODTablesByLOD, 1), int32(INDEX_NONE));
	TestEqual(TEXT("A LOD past the tables has none"), LODSelection::FindLODTableIndex(LODTablesByLOD, 5), int32(INDEX_NONE));
	TestEqual(TEXT("A negative LOD has none"), LODSelection::FindLODTableIndex(LODTablesByLOD, -1), int32(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningInstanceVisibilityTest,
	"System.Renderer.SkinningCache.Visibility.InstanceInViews",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningInstanceVisibilityTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	// Camera at the origin looking down +X, 90 degree field of view.
	const FMatrix ViewMatrix = FLookFromMatrix(FVector::ZeroVector, FVector(1, 0, 0), FVector(0, 0, 1));
	const FMatrix ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f), 1.0f, 1.0f, 10.0f);
	Views::FViewSnapshot View;
	View.ViewOrigin = FVector::ZeroVector;
	GetViewFrustumBounds(View.Frustum, ViewMatrix * ProjectionMatrix, false);
	const TArray<Views::FViewSnapshot> ViewSnapshots = { View };
	Views::FViewSnapshot RayTracedView = View;
	RayTracedView.bRayTraced = true;
	const TArray<Views::FViewSnapshot> RayTracedViews = { RayTracedView };

	TestTrue(TEXT("In front: visible"), Views::IsInstanceInViews(FVector(10000, 0, 0), 100.0f, ViewSnapshots, 0.0f));
	TestFalse(TEXT("Behind: hidden"), Views::IsInstanceInViews(FVector(-3000, 0, 0), 100.0f, ViewSnapshots, 5000.0f));
	TestTrue(TEXT("Behind within the ray tracing radius of a ray traced view: visible (reflections)"), Views::IsInstanceInViews(FVector(-3000, 0, 0), 100.0f, RayTracedViews, 5000.0f));
	TestFalse(TEXT("Behind beyond the ray tracing radius: hidden"), Views::IsInstanceInViews(FVector(-10000, 0, 0), 100.0f, RayTracedViews, 5000.0f));
	TestTrue(TEXT("Sphere crossing the frustum side: visible"), Views::IsInstanceInViews(FVector(10000, 10500, 0), 1000.0f, ViewSnapshots, 0.0f));
	TestFalse(TEXT("Far to the side: hidden"), Views::IsInstanceInViews(FVector(10000, 13000, 0), 100.0f, ViewSnapshots, 0.0f));
	TestFalse(TEXT("No views: hidden (callers treat no views as visible)"), Views::IsInstanceInViews(FVector(10000, 0, 0), 100.0f, {}, 5000.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRasterEntrySelectionTest,
	"System.Renderer.SkinningCache.Raster.EntrySelection",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRasterEntrySelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const auto MakeCandidates = []()
	{
		return TArray<Budget::FRasterEntryCandidate>
		{
			{ .Priority = 0.1f, .Size = 100, .Slot = 0, .LODIndex = 2 },
			{ .Priority = 0.9f, .Size = 400, .Slot = 1, .LODIndex = 0 },
			{ .Priority = 0.5f, .Size = 200, .Slot = 2, .LODIndex = 1 },
			{ .Priority = 0.5f, .Size = 200, .Slot = 3, .LODIndex = 1 }
		};
	};

	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("Everything fits"), Budget::SelectRasterEntries(Candidates, 900), 4);
		TestEqual(TEXT("Largest on screen first"), Candidates[0].Slot, 1u);
		TestEqual(TEXT("Equal priorities keep their order"), Candidates[1].Slot, 2u);
		TestEqual(TEXT("Smallest on screen last"), Candidates[3].Slot, 0u);
	}
	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("Budget for the two largest"), Budget::SelectRasterEntries(Candidates, 600), 2);
	}
	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("A smaller later entry does not jump the queue"), Budget::SelectRasterEntries(Candidates, 750), 2);
	}
	{
		TArray<Budget::FRasterEntryCandidate> Candidates = MakeCandidates();
		TestEqual(TEXT("No budget"), Budget::SelectRasterEntries(Candidates, 0), 0);
		TArray<Budget::FRasterEntryCandidate> Empty;
		TestEqual(TEXT("No candidates"), Budget::SelectRasterEntries(Empty, 100), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheHandOffTest,
	"System.Renderer.SkinningCache.HandOff",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheHandOffTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	int32 MeshObject = 0;
	int32 OtherMeshObject = 0;
	int32 RenderData = 0;
	int32 OtherRenderData = 0;
	const FHandOffKey Removed
	{
		  .MeshObject = &MeshObject
		, .RenderData = &RenderData
		, .NumSlots = 64
		, .Use = 3
		, .bRequired = false
		, .bReportsActiveSlots = true
	};

	TestTrue(TEXT("Recreated render state: replaces the mesh object, same component, mesh, slots and use"), CanHandOff(Removed, Removed));

	FHandOffKey Registered = Removed;
	Registered.MeshObject = &OtherMeshObject;
	TestFalse(TEXT("Replaces another mesh object"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.MeshObject = nullptr;
	TestFalse(TEXT("New render state (no replaced mesh object)"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.RenderData = &OtherRenderData;
	TestFalse(TEXT("Mesh swapped"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.NumSlots = 65;
	TestFalse(TEXT("Slot count changed"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.Use = 1;
	TestFalse(TEXT("Ray tracing use dropped"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.bRequired = true;
	TestFalse(TEXT("Cache now required"), CanHandOff(Removed, Registered));

	Registered = Removed;
	Registered.bReportsActiveSlots = false;
	TestFalse(TEXT("Provider no longer reports active slots"), CanHandOff(Removed, Registered));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
