// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SceneManagement.h"
#include "Skinning/SkinningCache.h"

namespace UE::SkinningRayTracingBudgetTests
{
	using namespace UE::SkinningCache;

	static FPrimitive* GetTestPrimitive(int32 Index)
	{
		static FPrimitive TestPrimitives[3];
		return &TestPrimitives[Index];
	}

	static int32 GetTestPrimitiveIndex(const FPrimitive* Primitive)
	{
		return int32(Primitive - GetTestPrimitive(0));
	}

	// LOD 0..2; LOD 2 is the coarsest.
	static const TArray<uint64> Costs = { 400, 200, 100 };

	static Budget::FRayTracingSlotCandidate MakeCandidate(float Priority, int32 DesiredLOD = 0, TConstArrayView<uint64> CostByLOD = Costs, int32 CurrentLOD = INDEX_NONE)
	{
		Budget::FRayTracingSlotCandidate Candidate;
		Candidate.Priority = Priority;
		Candidate.DesiredLOD = DesiredLOD;
		Candidate.MaxLOD = CostByLOD.Num() - 1;
		Candidate.CostByLOD = CostByLOD;
		Candidate.CurrentLOD = CurrentLOD;
		return Candidate;
	}

	/** Admitted LOD per candidate, "-" for fallback, e.g. "2 2 -". */
	static FString Admit(TConstArrayView<Budget::FRayTracingSlotCandidate> Candidates, uint64 BudgetBytes, uint64* OutUsed = nullptr, float CurrentPriorityScale = 1.0f)
	{
		TArray<int32> LODs;
		LODs.SetNumUninitialized(Candidates.Num());
		const uint64 Used = Budget::AdmitRayTracingSlots(Candidates, BudgetBytes, CurrentPriorityScale, LODs);

		if (OutUsed)
		{
			*OutUsed = Used;
		}

		TArray<FString> Items;
		for (int32 LOD : LODs)
		{
			Items.Add(LOD == INDEX_NONE ? FString(TEXT("-")) : FString::FromInt(LOD));
		}
		return FString::Join(Items, TEXT(" "));
	}

	static Views::FViewSnapshot MakeView(const FVector& Origin, bool bIsRayTraced, bool bIsLODSelectionView = true)
	{
		Views::FViewSnapshot View;
		View.ViewOrigin = Origin;
		// 90 degree field of view: ScreenMultiple 0.5.
		View.ViewToClip = FReversedZPerspectiveMatrix(UE_HALF_PI * 0.5f, 1.0f, 1.0f, 10.0f);
		View.bIsRayTraced = bIsRayTraced;
		View.bIsLODSelectionView = bIsLODSelectionView;
		return View;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingAdmissionTest,
	"System.Renderer.SkinningCache.Admission",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingAdmissionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingBudgetTests;

	const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Four = { MakeCandidate(4.0f), MakeCandidate(3.0f), MakeCandidate(2.0f), MakeCandidate(1.0f) };
	uint64 Used = 0;

	TestEqual(TEXT("Unlimited: every candidate at its desired LOD"), Admit(Four, 0, &Used), FString(TEXT("0 0 0 0")));
	TestEqual(TEXT("Unlimited: bytes"), Used, uint64(1600));

	TestEqual(TEXT("Coverage first: coarsest LOD in priority order until the budget is full"), Admit(Four, 300, &Used), FString(TEXT("2 2 2 -")));
	TestEqual(TEXT("Coverage: bytes"), Used, uint64(300));

	TestEqual(TEXT("Refinement: remaining budget upgrades in priority order, finest LOD that fits"), Admit(Four, 1000, &Used), FString(TEXT("0 0 2 2")));
	TestEqual(TEXT("Refinement: exact budget"), Used, uint64(1000));

	TestEqual(TEXT("Refinement: an intermediate LOD when the desired one does not fit"), Admit(Four, 800, &Used), FString(TEXT("0 1 2 2")));
	TestEqual(TEXT("Refinement: intermediate bytes"), Used, uint64(800));

	TestEqual(TEXT("Budget smaller than one slot: nothing admitted"), Admit(Four, 50), FString(TEXT("- - - -")));

	TestEqual(TEXT("Coverage of every candidate exactly fits: all admitted"), Admit(Four, 400, &Used), FString(TEXT("2 2 2 2")));
	TestEqual(TEXT("Coverage of every candidate exactly fits: bytes"), Used, uint64(400));

	{
		// The closer candidate has no finer table; the farther one still refines with the remaining budget.
		const TArray<uint64> CoarsestOnly = { 0, 0, 100 };
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Candidates = { MakeCandidate(3.0f, 0, CoarsestOnly), MakeCandidate(1.0f) };
		TestEqual(TEXT("Refinement past a closer slot without finer tables"), Admit(Candidates, 400, &Used), FString(TEXT("2 1")));
		TestEqual(TEXT("Refinement past a closer slot without finer tables: bytes"), Used, uint64(300));
	}

	{
		const TArray<uint64> NoCoarsest = { 400, 200, 0 };
		const TArray<uint64> NoTables = { 0, 0, 0 };
		const TArray<uint64> NoFinest = { 0, 200, 100 };
		const TArray<uint64> CheaperFiner = { 80, 150, 100 };

		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> MissingCoarsest = { MakeCandidate(1.0f, 0, NoCoarsest) };
		TestEqual(TEXT("Coverage at the coarsest LOD with a table"), Admit(MissingCoarsest, 200, &Used), FString(TEXT("1")));
		TestEqual(TEXT("Coverage at the coarsest LOD with a table: bytes"), Used, uint64(200));

		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Untraceable = { MakeCandidate(2.0f, 0, NoTables), MakeCandidate(1.0f, 2) };
		TestEqual(TEXT("Without tables: not admitted, and farther slots still are"), Admit(Untraceable, 100), FString(TEXT("- 2")));
		TestEqual(TEXT("Without tables, unlimited: not admitted"), Admit(Untraceable, 0), FString(TEXT("- 2")));

		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> MissingFinest = { MakeCandidate(1.0f, 0, NoFinest) };
		TestEqual(TEXT("Unlimited: the first LOD with a table from the desired one"), Admit(MissingFinest, 0), FString(TEXT("1")));

		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Refund = { MakeCandidate(1.0f, 0, CheaperFiner) };
		TestEqual(TEXT("Refinement to a cheaper finer LOD"), Admit(Refund, 100, &Used), FString(TEXT("0")));
		TestEqual(TEXT("Refinement to a cheaper finer LOD: charged its own cost"), Used, uint64(80));
	}

	{
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Candidates = { MakeCandidate(1.0f, 2), MakeCandidate(0.9f, 2, Costs, 2) };
		TestEqual(TEXT("Without hysteresis: the higher priority wins"), Admit(Candidates, 100), FString(TEXT("2 -")));
		TestEqual(TEXT("Hysteresis: a slot with a current LOD keeps it in a near tie"), Admit(Candidates, 100, nullptr, 1.25f), FString(TEXT("- 2")));

		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> CloserNewcomer = { MakeCandidate(1.5f, 2), MakeCandidate(1.0f, 2, Costs, 2) };
		TestEqual(TEXT("Hysteresis: a clearly closer slot still takes the budget"), Admit(CloserNewcomer, 100, nullptr, 1.25f), FString(TEXT("2 -")));

		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> BothCurrent = { MakeCandidate(1.0f, 2, Costs, 2), MakeCandidate(0.9f, 2, Costs, 2) };
		TestEqual(TEXT("Hysteresis: between current slots the higher priority wins"), Admit(BothCurrent, 100, nullptr, 1.25f), FString(TEXT("2 -")));

		TestEqual(TEXT("Hysteresis: scales below 1 do not penalize current slots"), Admit(Candidates, 100, nullptr, 0.5f), FString(TEXT("2 -")));
		TestEqual(TEXT("Hysteresis: unlimited budget ignores it"), Admit(Candidates, 0, nullptr, 1.25f), FString(TEXT("2 2")));

		// Coverage at LOD 2 for both (200), the remaining 100 refines one slot to LOD 1.
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Refined = { MakeCandidate(1.0f, 1, Costs, 2), MakeCandidate(0.9f, 1, Costs, 1) };
		TestEqual(TEXT("Without hysteresis: refinement in priority order"), Admit(Refined, 300), FString(TEXT("1 2")));
		TestEqual(TEXT("Hysteresis: a slot refined to its current LOD keeps it in a near tie"), Admit(Refined, 300, nullptr, 1.25f), FString(TEXT("2 1")));
	}

	{
		// Admission never exceeds the budget: the lowest priority slot falls back.
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> OverBudget = { MakeCandidate(1.0f, 2), MakeCandidate(2.0f, 2) };
		TestEqual(TEXT("Over the budget: lowest priority falls back"), Admit(OverBudget, 100, &Used), FString(TEXT("- 2")));
		TestEqual(TEXT("Over the budget: bytes within the budget"), Used, uint64(100));
	}

	{
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Ties = { MakeCandidate(1.0f, 2), MakeCandidate(1.0f, 2), MakeCandidate(1.0f, 2) };
		TestEqual(TEXT("Ties: lower index first"), Admit(Ties, 200), FString(TEXT("2 2 -")));
	}

	{
		// Two meshes with different costs share one budget.
		const TArray<uint64> SmallMesh = { 40, 20, 10 };
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Candidates = { MakeCandidate(3.0f, 2), MakeCandidate(2.0f, 0, SmallMesh), MakeCandidate(1.0f, 2) };
		// Coverage: 100 + 10 + 100; the small mesh's LOD 0 (+30) does not fit, LOD 1 (+10) does.
		TestEqual(TEXT("Per-candidate costs across meshes"), Admit(Candidates, 220, &Used), FString(TEXT("2 1 2")));
		TestEqual(TEXT("Per-candidate costs: bytes"), Used, uint64(220));
	}

	{
		// A LOD without a table (cost 0) between the desired and the coarsest LOD is never picked by refinement.
		const TArray<uint64> WithoutLOD1Table = { 60, 0, 10 };
		TestEqual(TEXT("Refinement skips LODs without a table"), Admit({ MakeCandidate(1.0f, 0, WithoutLOD1Table) }, 40, &Used), FString(TEXT("2")));
		TestEqual(TEXT("Refinement skips LODs without a table: bytes"), Used, uint64(10));
	}

	{
		// Strictly closest first: a cheaper farther slot does not take the budget a closer slot could not fit into.
		const TArray<uint64> SmallMesh = { 40, 20, 10 };
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Candidates = { MakeCandidate(3.0f, 2), MakeCandidate(2.0f, 2), MakeCandidate(1.0f, 2, SmallMesh) };
		TestEqual(TEXT("Closer slot does not fit: no farther slot admitted"), Admit(Candidates, 150, &Used), FString(TEXT("2 - -")));
		TestEqual(TEXT("Closer slot does not fit: leftover budget unused"), Used, uint64(100));
	}

	{
		// A far (priority 0) slot falls back entirely when nearer slots use the budget.
		const TArray<UE::SkinningCache::Budget::FRayTracingSlotCandidate> Candidates = { MakeCandidate(0.0f, 2), MakeCandidate(0.5f, 2) };
		TestEqual(TEXT("Priority 0 loses under competition"), Admit(Candidates, 100), FString(TEXT("- 2")));
		TestEqual(TEXT("Priority 0 is admitted when the budget allows"), Admit(Candidates, 200), FString(TEXT("2 2")));
	}

	TestEqual(TEXT("Desired LOD == coarsest: no refinement"), Admit({ MakeCandidate(1.0f, 2) }, 1000), FString(TEXT("2")));
	TestEqual(TEXT("No candidates"), Admit({}, 100, &Used), FString());
	TestEqual(TEXT("No candidates: no bytes"), Used, uint64(0));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingLODSelectionTest,
	"System.Renderer.SkinningCache.LODSelection",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingLODSelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingBudgetTests;

	// Screen sizes 0.5 / 0.25 / 0.1 for LODs 1..3; a radius squared of (size / 2)^2 sits exactly on a boundary.
	const TArray<float> ScreenSizes = { 1.0f, 0.5f, 0.25f, 0.1f };
	const TArray<float> Hysteresis = { 0.0f, 0.02f, 0.02f, 0.02f };
	const auto RadiusSquared = [](float ScreenSize) { return FMath::Square(ScreenSize * 0.5f); };

	TestEqual(TEXT("Between LOD 1 and LOD 2 thresholds: LOD 1"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(RadiusSquared(0.3f), ScreenSizes, Hysteresis, 1), 1);
	TestEqual(TEXT("Below every threshold: coarsest"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(0.0f, ScreenSizes, Hysteresis, 0), 3);
	TestEqual(TEXT("Views without LOD selection: LOD 0"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(MAX_flt, ScreenSizes, Hysteresis, 3), 0);
	TestEqual(TEXT("Hysteresis: coarser current LOD stays inside the band"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(RadiusSquared(0.26f), ScreenSizes, Hysteresis, 2), 2);
	TestEqual(TEXT("Hysteresis: past the band switches finer"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(RadiusSquared(0.28f), ScreenSizes, Hysteresis, 2), 1);
	TestEqual(TEXT("Hysteresis: finer current LOD switches coarser at the threshold"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(RadiusSquared(0.24f), ScreenSizes, Hysteresis, 1), 2);
	TestEqual(TEXT("Hysteresis: finer current LOD above the threshold stays"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(RadiusSquared(0.26f), ScreenSizes, Hysteresis, 1), 1);
	TestEqual(TEXT("Single LOD"), UE::SkinningCache::LODSelection::SelectScreenSizeLOD(0.0f, { 1.0f }, { 0.0f }, 0), 0);

	TestEqual(TEXT("Ray tracing LOD: no bias"), UE::SkinningCache::LODSelection::SelectRayTracingLOD(0, 0, 0, 0, 4), 0);
	TestEqual(TEXT("Ray tracing LOD: global bias"), UE::SkinningCache::LODSelection::SelectRayTracingLOD(0, 2, 0, 0, 4), 2);
	TestEqual(TEXT("Ray tracing LOD: bias clamped to the coarsest LOD"), UE::SkinningCache::LODSelection::SelectRayTracingLOD(1, 10, 0, 0, 4), 3);
	TestEqual(TEXT("Ray tracing LOD: negative bias ignored"), UE::SkinningCache::LODSelection::SelectRayTracingLOD(1, -2, 0, 0, 4), 1);
	TestEqual(TEXT("Ray tracing LOD: asset minimum"), UE::SkinningCache::LODSelection::SelectRayTracingLOD(0, 0, 2, 0, 4), 2);
	TestEqual(TEXT("Ray tracing LOD: never finer than the raster LOD"), UE::SkinningCache::LODSelection::SelectRayTracingLOD(3, 0, 1, 0, 4), 3);
	TestEqual(TEXT("Ray tracing LOD: first resident LOD"), UE::SkinningCache::LODSelection::SelectRayTracingLOD(0, 0, 0, 2, 4), 2);

	{
		const FVector Center(1000.0f, 0.0f, 0.0f);
		const float Radius = 100.0f;
		const UE::SkinningCache::Views::FViewSnapshot Near = MakeView(FVector::ZeroVector, true);
		const UE::SkinningCache::Views::FViewSnapshot Far = MakeView(FVector(-1000.0f, 0.0f, 0.0f), false);
		const float NearRadiusSquared = ComputeBoundsScreenRadiusSquared(FVector4(Center, 1.0f), Radius, FVector4(Near.ViewOrigin, 1.0f), Near.ViewToClip);

		TestTrue(TEXT("Screen radius: 90 degree view, radius 100 at distance 1000"), FMath::IsNearlyEqual(NearRadiusSquared, 0.0025f, 1e-6f));

		const UE::SkinningCache::Views::FViewSnapshot ViewSnapshots[] = { Far, Near };
		const UE::SkinningCache::Views::FScreenRadii Radii = UE::SkinningCache::Views::ComputeScreenRadii(Center, Radius, ViewSnapshots, 1.0f);
		TestTrue(TEXT("Screen radius: largest over views"), FMath::IsNearlyEqual(Radii.LOD, NearRadiusSquared));
		TestTrue(TEXT("Screen radius: ray tracing priority from ray traced views"), FMath::IsNearlyEqual(Radii.RayTracing, NearRadiusSquared));

		const UE::SkinningCache::Views::FViewSnapshot FarOnly[] = { Far };
		TestEqual(TEXT("Screen radius: views that are not ray traced give no priority"), UE::SkinningCache::Views::ComputeScreenRadii(Center, Radius, FarOnly, 1.0f).RayTracing, 0.0f);

		TestTrue(TEXT("Screen radius: LOD radius scale squared, clamped to 0.25..1"), FMath::IsNearlyEqual(UE::SkinningCache::Views::ComputeScreenRadii(Center, Radius, ViewSnapshots, 0.1f).LOD, NearRadiusSquared * 0.0625f));

		const UE::SkinningCache::Views::FViewSnapshot NoLOD[] = { MakeView(FVector::ZeroVector, true, false) };
		TestEqual(TEXT("Screen radius: view without LOD selection"), UE::SkinningCache::Views::ComputeScreenRadii(Center, Radius, NoLOD, 1.0f).LOD, MAX_flt);

		const UE::SkinningCache::Views::FScreenRadii None = UE::SkinningCache::Views::ComputeScreenRadii(Center, Radius, {}, 1.0f);
		TestTrue(TEXT("Screen radius: no views"), None.LOD == 0.0f && None.RayTracing == 0.0f);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingBuildPriorityTest,
	"System.Renderer.SkinningCache.BuildPriority",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingBuildPriorityTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingBudgetTests;

	const auto MakeCandidates = [](float Table0Slot0, float Table0Slot1, float Table1Slot0)
	{
		TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> Candidates;
		Candidates.Add({ .Ref = { .Primitive = GetTestPrimitive(0), .Slot = 0 }, .Priority = Table0Slot0, .NumTriangles = 100 });
		Candidates.Add({ .Ref = { .Primitive = GetTestPrimitive(0), .Slot = 1 }, .Priority = Table0Slot1, .NumTriangles = 100 });
		Candidates.Add({ .Ref = { .Primitive = GetTestPrimitive(1), .Slot = 0 }, .Priority = Table1Slot0, .NumTriangles = 100 });
		return Candidates;
	};

	TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> Entries = MakeCandidates(1.0f, 5.0f, 3.0f);
	const auto Describe = [](TConstArrayView<FSlotRef> Slots)
	{
		TArray<FString> Items;
		for (const FSlotRef& Ref : Slots)
		{
			Items.Add(FString::Printf(TEXT("%d:%u"), GetTestPrimitiveIndex(Ref.Primitive), Ref.Slot));
		}
		return FString::Join(Items, TEXT(" "));
	};

	TArray<FSlotRef> Builds;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 0, Builds);
	TestEqual(TEXT("Highest priority first"), Describe(Builds), FString(TEXT("0:1 1:0 0:0")));

	Entries = MakeCandidates(1.0f, 5.0f, 3.0f);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 200, Builds);
	TestEqual(TEXT("Cap keeps the highest priorities"), Describe(Builds), FString(TEXT("0:1 1:0")));

	TArray<UE::SkinningCache::Budget::FRayTracingBuildCandidate> Equal = MakeCandidates(2.0f, 2.0f, 2.0f);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Equal, 0, Builds);
	TestEqual(TEXT("Equal priorities: entry and slot order"), Describe(Builds), FString(TEXT("0:0 0:1 1:0")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
