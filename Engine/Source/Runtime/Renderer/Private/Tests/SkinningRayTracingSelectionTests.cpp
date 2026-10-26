// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/SkinningCache.h"

namespace UE::SkinningRayTracingSelectionTests
{
	using namespace UE::SkinningCache;

	static void AddCandidates(TArray<Budget::FBuildCandidate>& Candidates, int32 LODTableIndex, std::initializer_list<uint32> UnbuiltSlots, uint32 NumTrianglesPerSlot, float Priority)
	{
		for (uint32 Slot : UnbuiltSlots)
		{
			Candidates.Add(
			{
				  .Ref = { .LODTableIndex = LODTableIndex, .Slot = Slot }
				, .Priority = Priority
				, .NumTriangles = NumTrianglesPerSlot
			});
		}
	}

	/** "E:S" per slot, e.g. "0:3 2:1". */
	static FString Describe(TConstArrayView<FSlotRef> Slots)
	{
		TArray<FString> Items;
		for (const FSlotRef& Ref : Slots)
		{
			Items.Add(FString::Printf(TEXT("%d:%u"), Ref.LODTableIndex, Ref.Slot));
		}
		return FString::Join(Items, TEXT(" "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingInitialBuildsTest,
	"System.Renderer.SkinningCache.InitialBuilds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingInitialBuildsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingSelectionTests;

	// Table 0 has three unbuilt slots, table 2 one. Equal priorities: table and slot order.
	const float EqualPriority = 1.0f;
	TArray<UE::SkinningCache::Budget::FBuildCandidate> Entries;
	AddCandidates(Entries, 0, { 0, 1, 3 }, 100, EqualPriority);
	AddCandidates(Entries, 2, { 5 }, 100, EqualPriority);
	TArray<FSlotRef> Builds;

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 0, Builds);
	TestEqual(TEXT("Unlimited: every unbuilt active slot"), Describe(Builds), FString(TEXT("0:0 0:1 0:3 2:5")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 250, Builds);
	TestEqual(TEXT("Cap: whole slots within the cap"), Describe(Builds), FString(TEXT("0:0 0:1")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 10, Builds);
	TestEqual(TEXT("Cap smaller than one slot still builds one slot"), Describe(Builds), FString(TEXT("0:0")));

	// Every kind of build (spawn, LOD change, activation) shares one order: the highest priority first.
	TArray<UE::SkinningCache::Budget::FBuildCandidate> Mixed;
	AddCandidates(Mixed, 0, { 0 }, 100, 1.0f);
	AddCandidates(Mixed, 1, { 0, 1 }, 100, 4.0f);
	AddCandidates(Mixed, 2, { 0 }, 100, 2.0f);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Mixed, 300, Builds);
	TestEqual(TEXT("Highest priority first within the cap"), Describe(Builds), FString(TEXT("1:0 1:1 2:0")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Mixed, 10, Builds);
	TestEqual(TEXT("Over the cap: only the highest priority slot"), Describe(Builds), FString(TEXT("1:0")));

	// Recomputing without building (a scene update without a render) gives the same selection.
	TArray<FSlotRef> First;
	TArray<FSlotRef> Second;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 150, First);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 150, Second);
	TestEqual(TEXT("Idempotent"), Describe(Second), Describe(First));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds({}, 0, Builds);
	TestTrue(TEXT("Nothing unbuilt: nothing selected"), Builds.IsEmpty());

	TArray<UE::SkinningCache::Budget::FBuildCandidate> NoTriangles;
	AddCandidates(NoTriangles, 0, { 0, 1 }, 0, EqualPriority);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(NoTriangles, 1, Builds);
	TestEqual(TEXT("Slots without triangles count as one"), Describe(Builds), FString(TEXT("0:0")));

	return true;
}

#if RHI_RAYTRACING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingTraceableTest,
	"System.Renderer.SkinningCache.RayTraceable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingTraceableTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	TestTrue(TEXT("Built: traced"), IsRayTraceable(EBLASState::Built));
	TestTrue(TEXT("Pending (built this frame): traced"), IsRayTraceable(EBLASState::Pending));
	TestFalse(TEXT("Unbuilt (over the build budget): static reference pose"), IsRayTraceable(EBLASState::Unbuilt));
	TestFalse(TEXT("No geometry or not admitted: static reference pose"), IsRayTraceable(EBLASState::None));

	const FSlotRef Ref{ .LODTableIndex = 123456, .Slot = 98765 };
	const FSlotRef RoundTrip = Layout::UnpackSlotRef(Layout::PackSlotRef(Ref));
	TestTrue(TEXT("Slot refs survive the request user data"), RoundTrip.LODTableIndex == Ref.LODTableIndex && RoundTrip.Slot == Ref.Slot);
	return true;
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
