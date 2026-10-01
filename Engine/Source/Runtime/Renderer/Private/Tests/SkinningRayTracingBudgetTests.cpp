// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SceneManagement.h"
#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheUtils.h"

namespace UE::SkinningRayTracingBudgetTests
{
	using namespace UE::SkinningCache;

	// LOD 0..2; LOD 2 is the coarsest.
	static const TArray<uint64> Costs = { 400, 200, 100 };

	static FRayTracingCandidate MakeCandidate(float Priority, int32 DesiredLOD = 0, int32 ResidentLOD = INDEX_NONE, TConstArrayView<uint64> CostByLOD = Costs)
	{
		FRayTracingCandidate Candidate;
		Candidate.Priority = Priority;
		Candidate.DesiredLOD = DesiredLOD;
		Candidate.CoarsestLOD = CostByLOD.Num() - 1;
		Candidate.ResidentLOD = ResidentLOD;
		Candidate.CostByLOD = CostByLOD;
		return Candidate;
	}

	/** Admitted LOD per candidate, "-" for fallback, e.g. "2 2 -". */
	static FString Admit(TConstArrayView<FRayTracingCandidate> Candidates, uint64 BudgetBytes, float ResidentMargin = 0.25f, uint64* OutUsed = nullptr)
	{
		TArray<int32> LODs;
		LODs.SetNumUninitialized(Candidates.Num());
		const uint64 Used = AdmitRayTracingSlots(Candidates, BudgetBytes, ResidentMargin, LODs);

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

	static FViewSnapshot MakeView(const FVector& Origin, bool bRayTraced, bool bSelectsLOD = true)
	{
		FViewSnapshot View;
		View.ViewOrigin = Origin;
		// 90 degree field of view: ScreenMultiple 0.5.
		View.ViewToClip = FReversedZPerspectiveMatrix(UE_HALF_PI * 0.5f, 1.0f, 1.0f, 10.0f);
		View.bRayTraced = bRayTraced;
		View.bSelectsLOD = bSelectsLOD;
		return View;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingAdmissionTest,
	"System.Renderer.SkinningCache.Admission",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingAdmissionTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingBudgetTests;

	const TArray<FRayTracingCandidate> Four = { MakeCandidate(4.0f), MakeCandidate(3.0f), MakeCandidate(2.0f), MakeCandidate(1.0f) };
	uint64 Used = 0;

	TestEqual(TEXT("Unlimited: every candidate at its desired LOD"), Admit(Four, 0, 0.25f, &Used), FString(TEXT("0 0 0 0")));
	TestEqual(TEXT("Unlimited: bytes"), Used, uint64(1600));

	TestEqual(TEXT("Coverage first: coarsest LOD in priority order until the budget is full"), Admit(Four, 300, 0.25f, &Used), FString(TEXT("2 2 2 -")));
	TestEqual(TEXT("Coverage: bytes"), Used, uint64(300));

	TestEqual(TEXT("Refinement: remaining budget upgrades in priority order, finest LOD that fits"), Admit(Four, 1000, 0.25f, &Used), FString(TEXT("0 0 2 2")));
	TestEqual(TEXT("Refinement: exact budget"), Used, uint64(1000));

	TestEqual(TEXT("Refinement: an intermediate LOD when the desired one does not fit"), Admit(Four, 800, 0.25f, &Used), FString(TEXT("0 1 2 2")));
	TestEqual(TEXT("Refinement: intermediate bytes"), Used, uint64(800));

	TestEqual(TEXT("Budget smaller than one slot: nothing admitted"), Admit(Four, 50), FString(TEXT("- - - -")));

	{
		// The resident slot keeps its place against a slightly higher newcomer.
		const TArray<FRayTracingCandidate> Candidates = { MakeCandidate(1.0f, 2), MakeCandidate(0.9f, 2, 2) };
		TestEqual(TEXT("Resident margin keeps the resident slot"), Admit(Candidates, 100), FString(TEXT("- 2")));
		TestEqual(TEXT("Without a margin the higher priority wins"), Admit(Candidates, 100, 0.0f), FString(TEXT("2 -")));

		const TArray<FRayTracingCandidate> Overtaken = { MakeCandidate(2.0f, 2), MakeCandidate(0.9f, 2, 2) };
		TestEqual(TEXT("A clearly higher priority overtakes the resident slot"), Admit(Overtaken, 100), FString(TEXT("2 -")));
	}

	{
		// Resident slots never exceed the budget: the lowest ranked resident slot falls back.
		const TArray<FRayTracingCandidate> Residents = { MakeCandidate(1.0f, 2, 2), MakeCandidate(2.0f, 2, 2) };
		TestEqual(TEXT("Residents over the budget: lowest rank falls back"), Admit(Residents, 100, 0.25f, &Used), FString(TEXT("- 2")));
		TestEqual(TEXT("Residents over the budget: bytes within the budget"), Used, uint64(100));
	}

	{
		const TArray<FRayTracingCandidate> Ties = { MakeCandidate(1.0f, 2), MakeCandidate(1.0f, 2), MakeCandidate(1.0f, 2) };
		TestEqual(TEXT("Ties: lower index first"), Admit(Ties, 200), FString(TEXT("2 2 -")));
	}

	{
		// Two meshes with different costs share one budget.
		const TArray<uint64> SmallMesh = { 40, 20, 10 };
		const TArray<FRayTracingCandidate> Candidates = { MakeCandidate(3.0f, 2), MakeCandidate(2.0f, 0, INDEX_NONE, SmallMesh), MakeCandidate(1.0f, 2) };
		// Coverage: 100 + 10 + 100; the small mesh's LOD 0 (+30) does not fit, LOD 1 (+10) does.
		TestEqual(TEXT("Per-candidate costs across meshes"), Admit(Candidates, 220, 0.25f, &Used), FString(TEXT("2 1 2")));
		TestEqual(TEXT("Per-candidate costs: bytes"), Used, uint64(220));
	}

	{
		// A LOD without a table (cost 0) between the desired and the coarsest LOD is never picked by refinement.
		const TArray<uint64> WithoutLOD1Table = { 60, 0, 10 };
		TestEqual(TEXT("Refinement skips LODs without a table"), Admit({ MakeCandidate(1.0f, 0, INDEX_NONE, WithoutLOD1Table) }, 40, 0.25f, &Used), FString(TEXT("2")));
		TestEqual(TEXT("Refinement skips LODs without a table: bytes"), Used, uint64(10));
	}

	{
		// Strictly closest first: a cheaper farther slot does not take the budget a closer slot could not fit into.
		const TArray<uint64> SmallMesh = { 40, 20, 10 };
		const TArray<FRayTracingCandidate> Candidates = { MakeCandidate(3.0f, 2), MakeCandidate(2.0f, 2), MakeCandidate(1.0f, 2, INDEX_NONE, SmallMesh) };
		TestEqual(TEXT("Closer slot does not fit: no farther slot admitted"), Admit(Candidates, 150, 0.0f, &Used), FString(TEXT("2 - -")));
		TestEqual(TEXT("Closer slot does not fit: leftover budget unused"), Used, uint64(100));
	}

	{
		// A far (priority 0) slot falls back entirely when nearer slots use the budget.
		const TArray<FRayTracingCandidate> Candidates = { MakeCandidate(0.0f, 2), MakeCandidate(0.5f, 2) };
		TestEqual(TEXT("Priority 0 loses under competition"), Admit(Candidates, 100), FString(TEXT("- 2")));
		TestEqual(TEXT("Priority 0 is admitted when the budget allows"), Admit(Candidates, 200), FString(TEXT("2 2")));
	}

	TestEqual(TEXT("Desired LOD == coarsest: no refinement"), Admit({ MakeCandidate(1.0f, 2) }, 1000), FString(TEXT("2")));
	TestEqual(TEXT("No candidates"), Admit({}, 100, 0.25f, &Used), FString());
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

	TestEqual(TEXT("Between LOD 1 and LOD 2 thresholds: LOD 1"), SelectScreenSizeLOD(RadiusSquared(0.3f), ScreenSizes, Hysteresis, 1), 1);
	TestEqual(TEXT("Below every threshold: coarsest"), SelectScreenSizeLOD(0.0f, ScreenSizes, Hysteresis, 0), 3);
	TestEqual(TEXT("Views without LOD selection: LOD 0"), SelectScreenSizeLOD(MAX_flt, ScreenSizes, Hysteresis, 3), 0);
	TestEqual(TEXT("Hysteresis: coarser current LOD stays inside the band"), SelectScreenSizeLOD(RadiusSquared(0.26f), ScreenSizes, Hysteresis, 2), 2);
	TestEqual(TEXT("Hysteresis: past the band switches finer"), SelectScreenSizeLOD(RadiusSquared(0.28f), ScreenSizes, Hysteresis, 2), 1);
	TestEqual(TEXT("Hysteresis: finer current LOD switches coarser at the threshold"), SelectScreenSizeLOD(RadiusSquared(0.24f), ScreenSizes, Hysteresis, 1), 2);
	TestEqual(TEXT("Hysteresis: finer current LOD above the threshold stays"), SelectScreenSizeLOD(RadiusSquared(0.26f), ScreenSizes, Hysteresis, 1), 1);
	TestEqual(TEXT("Single LOD"), SelectScreenSizeLOD(0.0f, { 1.0f }, { 0.0f }, 0), 0);

	TestEqual(TEXT("Ray tracing LOD: no bias"), SelectRayTracingLOD(0, 0, 0, 0, 4), 0);
	TestEqual(TEXT("Ray tracing LOD: global bias"), SelectRayTracingLOD(0, 2, 0, 0, 4), 2);
	TestEqual(TEXT("Ray tracing LOD: bias clamped to the coarsest LOD"), SelectRayTracingLOD(1, 10, 0, 0, 4), 3);
	TestEqual(TEXT("Ray tracing LOD: negative bias ignored"), SelectRayTracingLOD(1, -2, 0, 0, 4), 1);
	TestEqual(TEXT("Ray tracing LOD: asset minimum"), SelectRayTracingLOD(0, 0, 2, 0, 4), 2);
	TestEqual(TEXT("Ray tracing LOD: never finer than the raster LOD"), SelectRayTracingLOD(3, 0, 1, 0, 4), 3);
	TestEqual(TEXT("Ray tracing LOD: first resident LOD"), SelectRayTracingLOD(0, 0, 0, 2, 4), 2);

	{
		const FVector Center(1000.0f, 0.0f, 0.0f);
		const float Radius = 100.0f;
		const FViewSnapshot Near = MakeView(FVector::ZeroVector, true);
		const FViewSnapshot Far = MakeView(FVector(-1000.0f, 0.0f, 0.0f), false);
		const float NearRadiusSquared = ComputeBoundsScreenRadiusSquared(FVector4(Center, 1.0f), Radius, FVector4(Near.ViewOrigin, 1.0f), Near.ViewToClip);

		TestTrue(TEXT("Screen radius: 90 degree view, radius 100 at distance 1000"), FMath::IsNearlyEqual(NearRadiusSquared, 0.0025f, 1e-6f));

		const FViewSnapshot Views[] = { Far, Near };
		const FScreenRadii Radii = ComputeScreenRadii(Center, Radius, Views, 1.0f);
		TestTrue(TEXT("Screen radius: largest over views"), FMath::IsNearlyEqual(Radii.LOD, NearRadiusSquared));
		TestTrue(TEXT("Screen radius: ray tracing priority from ray traced views"), FMath::IsNearlyEqual(Radii.RayTracing, NearRadiusSquared));

		const FViewSnapshot FarOnly[] = { Far };
		TestEqual(TEXT("Screen radius: views that are not ray traced give no priority"), ComputeScreenRadii(Center, Radius, FarOnly, 1.0f).RayTracing, 0.0f);

		TestTrue(TEXT("Screen radius: LOD radius scale squared, clamped to 0.25..1"), FMath::IsNearlyEqual(ComputeScreenRadii(Center, Radius, Views, 0.1f).LOD, NearRadiusSquared * 0.0625f));

		const FViewSnapshot NoLOD[] = { MakeView(FVector::ZeroVector, true, false) };
		TestEqual(TEXT("Screen radius: view without LOD selection"), ComputeScreenRadii(Center, Radius, NoLOD, 1.0f).LOD, MAX_flt);

		const FScreenRadii None = ComputeScreenRadii(Center, Radius, {}, 1.0f);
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

	TBitArray<> Active0(false, 8);
	Active0[0] = true;
	Active0[1] = true;
	TBitArray<> Active1(false, 8);
	Active1[0] = true;
	const TBitArray<> None(false, 8);
	const TArray<float> Priorities0 = { 1.0f, 5.0f };
	const TArray<float> Priorities1 = { 3.0f };

	FBuildSelectionInput Entry0;
	Entry0.ActiveBits = &Active0;
	Entry0.BuiltBits = &None;
	Entry0.NumTrianglesPerSlot = 100;
	Entry0.SlotPriorities = &Priorities0;

	FBuildSelectionInput Entry1 = Entry0;
	Entry1.ActiveBits = &Active1;
	Entry1.SlotPriorities = &Priorities1;

	const TArray<FBuildSelectionInput> Entries = { Entry0, Entry1 };
	const auto Describe = [](TConstArrayView<FSlotRef> Slots)
	{
		TArray<FString> Items;
		for (const FSlotRef& Ref : Slots)
		{
			Items.Add(FString::Printf(TEXT("%d:%u"), Ref.LODTableIndex, Ref.Slot));
		}
		return FString::Join(Items, TEXT(" "));
	};

	TArray<FSlotRef> Builds;
	SelectRayTracingInitialBuilds(Entries, 0, Builds);
	TestEqual(TEXT("Highest priority first"), Describe(Builds), FString(TEXT("0:1 1:0 0:0")));

	SelectRayTracingInitialBuilds(Entries, 200, Builds);
	TestEqual(TEXT("Cap keeps the highest priorities"), Describe(Builds), FString(TEXT("0:1 1:0")));

	const TArray<float> Equal0 = { 2.0f, 2.0f };
	const TArray<float> Equal1 = { 2.0f };
	Entry0.SlotPriorities = &Equal0;
	Entry1.SlotPriorities = &Equal1;
	SelectRayTracingInitialBuilds({ Entry0, Entry1 }, 0, Builds);
	TestEqual(TEXT("Equal priorities: entry and slot order"), Describe(Builds), FString(TEXT("0:0 0:1 1:0")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
