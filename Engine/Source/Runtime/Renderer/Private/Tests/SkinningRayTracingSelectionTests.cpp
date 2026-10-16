// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheTypes.h"

namespace UE::SkinningRayTracingSelectionTests
{
	using namespace UE::SkinningCache;

	static TBitArray<> MakeBits(std::initializer_list<int32> Slots, int32 NumSlots)
	{
		TBitArray<> Bits(false, NumSlots);
		for (int32 Slot : Slots)
		{
			Bits[Slot] = true;
		}
		return Bits;
	}

	static Budget::FBuildSelectionInput MakeEntry(const TBitArray<>& UnbuiltSlots, uint32 NumTrianglesPerSlot)
	{
		Budget::FBuildSelectionInput Entry;
		Entry.UnbuiltSlots = &UnbuiltSlots;
		Entry.NumTrianglesPerSlot = NumTrianglesPerSlot;
		return Entry;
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

	const TBitArray<> Unbuilt0 = MakeBits({ 0, 1, 3 }, 8);
	const TBitArray<> Unbuilt2 = MakeBits({ 5 }, 8);

	// Entry 1 has no ray tracing half (null bits); entry 2 has one unbuilt slot. No priorities: entry and slot order.
	TArray<UE::SkinningCache::Budget::FBuildSelectionInput> Entries = { MakeEntry(Unbuilt0, 100), UE::SkinningCache::Budget::FBuildSelectionInput(), MakeEntry(Unbuilt2, 100) };
	TArray<FSlotRef> Builds;

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 0, Builds);
	TestEqual(TEXT("Unlimited: every unbuilt active slot"), Describe(Builds), FString(TEXT("0:0 0:1 0:3 2:5")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 250, Builds);
	TestEqual(TEXT("Cap: whole slots within the cap"), Describe(Builds), FString(TEXT("0:0 0:1")));

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 10, Builds);
	TestEqual(TEXT("Cap smaller than one slot still builds one slot"), Describe(Builds), FString(TEXT("0:0")));

	// A primitive registered this frame (new or recreated render state) builds every slot first; capped slots fill the rest.
	TArray<UE::SkinningCache::Budget::FBuildSelectionInput> Registered = Entries;
	Registered[2].bIsUncapped = true;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Registered, 10, Builds);
	TestEqual(TEXT("Uncapped slots ignore the cap, capped slots wait"), Describe(Builds), FString(TEXT("2:5")));

	Registered[0].bIsUncapped = true;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Registered, 10, Builds);
	TestEqual(TEXT("Every uncapped slot builds"), Describe(Builds), FString(TEXT("0:0 0:1 0:3 2:5")));

	// Recomputing without building (a scene update without a render) gives the same selection.
	TArray<FSlotRef> First;
	TArray<FSlotRef> Second;
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 150, First);
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Entries, 150, Second);
	TestEqual(TEXT("Idempotent"), Describe(Second), Describe(First));

	const TBitArray<> NoneUnbuilt = MakeBits({}, 8);
	const TArray<UE::SkinningCache::Budget::FBuildSelectionInput> Done = { MakeEntry(NoneUnbuilt, 100) };
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(Done, 0, Builds);
	TestTrue(TEXT("Nothing unbuilt: nothing selected"), Builds.IsEmpty());

	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds({}, 0, Builds);
	TestTrue(TEXT("No entries"), Builds.IsEmpty());

	// Slots past the first word.
	const TBitArray<> Wide = MakeBits({ 31, 70 }, 80);
	const TArray<UE::SkinningCache::Budget::FBuildSelectionInput> WideEntries = { MakeEntry(Wide, 1) };
	UE::SkinningCache::Budget::SelectRayTracingInitialBuilds(WideEntries, 0, Builds);
	TestEqual(TEXT("Multi-word bit arrays"), Describe(Builds), FString(TEXT("0:31 0:70")));

	return true;
}

#if RHI_RAYTRACING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingTracedLODTest,
	"System.Renderer.SkinningCache.RayTracedLOD",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingTracedLODTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	constexpr int32 MinLOD = 1;
	constexpr EBLASState None = EBLASState::None;
	constexpr EBLASState Unbuilt = EBLASState::Unbuilt;
	constexpr EBLASState Pending = EBLASState::Pending;
	constexpr EBLASState Built = EBLASState::Built;

	// Admitted LOD 2, older ray traced LOD 3.
	TestEqual(TEXT("Admitted built: traced"), LODSelection::SelectRayTracedLOD(2, Built, 3, Built, MinLOD), 2);
	TestEqual(TEXT("Admitted pending, older traceable: older kept"), LODSelection::SelectRayTracedLOD(2, Pending, 3, Built, MinLOD), 3);
	TestEqual(TEXT("Admitted pending, older gone: admitted traced"), LODSelection::SelectRayTracedLOD(2, Pending, 3, None, MinLOD), 2);
	TestEqual(TEXT("Admitted unbuilt, older traceable: older kept"), LODSelection::SelectRayTracedLOD(2, Unbuilt, 3, Pending, MinLOD), 3);
	TestEqual(TEXT("Admitted unbuilt, older gone: static fallback"), LODSelection::SelectRayTracedLOD(2, Unbuilt, 3, Unbuilt, MinLOD), int32(INDEX_NONE));
	TestEqual(TEXT("Older below the selectable LODs is not kept"), LODSelection::SelectRayTracedLOD(2, Pending, 0, Built, MinLOD), 2);
	TestEqual(TEXT("Same LOD traceable"), LODSelection::SelectRayTracedLOD(2, Pending, 2, Pending, MinLOD), 2);
	TestEqual(TEXT("Not admitted (over budget): static fallback, the older LOD is released"), LODSelection::SelectRayTracedLOD(INDEX_NONE, None, 3, Built, MinLOD), int32(INDEX_NONE));
	TestEqual(TEXT("Not admitted, nothing traced"), LODSelection::SelectRayTracedLOD(INDEX_NONE, None, INDEX_NONE, None, MinLOD), int32(INDEX_NONE));

	TestTrue(TEXT("The older LOD's entry stays while the admitted BLAS is not built"), LODSelection::ShouldKeepOlderLOD(2, Pending, 3, MinLOD));
	TestFalse(TEXT("Released once the admitted BLAS is built"), LODSelection::ShouldKeepOlderLOD(2, Built, 3, MinLOD));
	TestFalse(TEXT("No older LOD"), LODSelection::ShouldKeepOlderLOD(2, Unbuilt, INDEX_NONE, MinLOD));
	TestFalse(TEXT("Older LOD below the selectable LODs"), LODSelection::ShouldKeepOlderLOD(2, Unbuilt, 0, MinLOD));
	TestFalse(TEXT("Not admitted: the older LOD's entry is released"), LODSelection::ShouldKeepOlderLOD(INDEX_NONE, None, 3, MinLOD));

	const FSlotRef Ref{ .LODTableIndex = 123456, .Slot = 98765 };
	const FSlotRef RoundTrip = Layout::UnpackSlotRef(Layout::PackSlotRef(Ref));
	TestTrue(TEXT("Slot refs survive the request user data"), RoundTrip.LODTableIndex == Ref.LODTableIndex && RoundTrip.Slot == Ref.Slot);
	return true;
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
