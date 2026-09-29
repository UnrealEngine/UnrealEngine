// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/SkinningCache.h"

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

	static FSkinningCacheRayTracingEntrySlots MakeEntry(const TBitArray<>& ActiveBits, const TBitArray<>& BuiltBits, uint32 NumTrianglesPerSlot, bool bGatheredThisFrame = false)
	{
		FSkinningCacheRayTracingEntrySlots Entry;
		Entry.ActiveBits = &ActiveBits;
		Entry.BuiltBits = &BuiltBits;
		Entry.NumTrianglesPerSlot = NumTrianglesPerSlot;
		Entry.bGatheredThisFrame = bGatheredThisFrame;
		return Entry;
	}

	/** "E:S" per slot, e.g. "0:3 2:1". */
	static FString Describe(TConstArrayView<FSkinningCacheSlotRef> Slots)
	{
		TArray<FString> Items;
		for (const FSkinningCacheSlotRef& Ref : Slots)
		{
			Items.Add(FString::Printf(TEXT("%d:%u"), Ref.EntryIndex, Ref.Slot));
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

	const TBitArray<> None8 = MakeBits({}, 8);
	const TBitArray<> Active0 = MakeBits({ 0, 1, 3 }, 8);
	const TBitArray<> Active2 = MakeBits({ 2, 5 }, 8);
	const TBitArray<> Built2 = MakeBits({ 2 }, 8);

	// Entry 1 is removed (null bits); entry 2 has one built slot, which is never selected again.
	TArray<FSkinningCacheRayTracingEntrySlots> Entries = { MakeEntry(Active0, None8, 100), FSkinningCacheRayTracingEntrySlots(), MakeEntry(Active2, Built2, 100) };
	FSkinningCacheRayTracingInitialBuilds Builds;

	SelectRayTracingInitialBuilds(Entries, 0, 0, Builds);
	TestEqual(TEXT("Unlimited: every unbuilt active slot"), Describe(Builds.Slots), FString(TEXT("0:0 0:1 0:3 2:5")));
	TestEqual(TEXT("Unlimited: cursor stays"), Builds.NextCursor, 0);

	SelectRayTracingInitialBuilds(Entries, 0, 250, Builds);
	TestEqual(TEXT("Cap: whole slots within the cap"), Describe(Builds.Slots), FString(TEXT("0:0 0:1")));
	TestEqual(TEXT("Cap: next selection starts after the last entry served"), Builds.NextCursor, 1);

	// Round robin: resumes at the cursor.
	SelectRayTracingInitialBuilds(Entries, Builds.NextCursor, 150, Builds);
	TestEqual(TEXT("Round robin: resumes at the cursor, skipping removed entries"), Describe(Builds.Slots), FString(TEXT("2:5")));
	TestEqual(TEXT("Round robin: the cap stopped at entry 0, after serving entry 2"), Builds.NextCursor, 0);

	SelectRayTracingInitialBuilds(Entries, 2, 1000, Builds);
	TestEqual(TEXT("Cursor stays when the cap was not reached"), Builds.NextCursor, 2);

	SelectRayTracingInitialBuilds(Entries, 2, 150, Builds);
	TestEqual(TEXT("Round robin: wraps around"), Describe(Builds.Slots), FString(TEXT("2:5")));

	SelectRayTracingInitialBuilds(Entries, 2, 100, Builds);
	TestEqual(TEXT("Cap hit at the end wraps the cursor"), Builds.NextCursor, 0);

	SelectRayTracingInitialBuilds(Entries, 0, 10, Builds);
	TestEqual(TEXT("Cap smaller than one slot still builds one slot"), Describe(Builds.Slots), FString(TEXT("0:0")));
	TestEqual(TEXT("Cap smaller than one slot: cursor moves on"), Builds.NextCursor, 1);

	SelectRayTracingInitialBuilds(Entries, 7, 0, Builds);
	TestEqual(TEXT("Out of range cursor restarts at 0"), Describe(Builds.Slots), FString(TEXT("0:0 0:1 0:3 2:5")));

	// Recomputing without building (a scene update without a render) gives the same selection.
	FSkinningCacheRayTracingInitialBuilds First;
	FSkinningCacheRayTracingInitialBuilds Second;
	SelectRayTracingInitialBuilds(Entries, 1, 150, First);
	SelectRayTracingInitialBuilds(Entries, 1, 150, Second);
	TestEqual(TEXT("Idempotent: slots"), Describe(Second.Slots), Describe(First.Slots));
	TestEqual(TEXT("Idempotent: cursor"), Second.NextCursor, First.NextCursor);

	const TBitArray<> AllBuilt = MakeBits({ 2, 5 }, 8);
	const TArray<FSkinningCacheRayTracingEntrySlots> Done = { MakeEntry(Active2, AllBuilt, 100) };
	SelectRayTracingInitialBuilds(Done, 0, 0, Builds);
	TestTrue(TEXT("Nothing unbuilt: nothing selected"), Builds.Slots.IsEmpty());

	SelectRayTracingInitialBuilds({}, 3, 0, Builds);
	TestTrue(TEXT("No entries"), Builds.Slots.IsEmpty() && Builds.NextCursor == 0);

	// Slots past the first word.
	const TBitArray<> Wide = MakeBits({ 31, 32, 70 }, 80);
	const TBitArray<> WideBuilt = MakeBits({ 32 }, 80);
	const TArray<FSkinningCacheRayTracingEntrySlots> WideEntries = { MakeEntry(Wide, WideBuilt, 1) };
	SelectRayTracingInitialBuilds(WideEntries, 0, 0, Builds);
	TestEqual(TEXT("Multi-word bit arrays"), Describe(Builds.Slots), FString(TEXT("0:31 0:70")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingRefitCandidatesTest,
	"System.Renderer.SkinningCache.RefitCandidates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingRefitCandidatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingSelectionTests;

	// Entry 0: built 0, 2 (1, 3 unbuilt), gathered. Entry 1: removed. Entry 2: built 1, not gathered. Entry 3: built 0, 4, gathered.
	const TBitArray<> Active0 = MakeBits({ 0, 1, 2, 3 }, 8);
	const TBitArray<> Built0 = MakeBits({ 0, 2 }, 8);
	const TBitArray<> Active2 = MakeBits({ 1 }, 8);
	const TBitArray<> Built2 = MakeBits({ 1 }, 8);
	const TBitArray<> Active3 = MakeBits({ 0, 4 }, 8);
	const TBitArray<> Built3 = MakeBits({ 0, 4 }, 8);

	const TArray<FSkinningCacheRayTracingEntrySlots> Entries =
	{
		MakeEntry(Active0, Built0, 100, true),
		FSkinningCacheRayTracingEntrySlots(),
		MakeEntry(Active2, Built2, 100, false),
		MakeEntry(Active3, Built3, 100, true),
	};

	FSkinningCacheSlotRefArray Refits;
	SelectRayTracingRefitCandidates(Entries, [](const FSkinningCacheSlotRef&) { return false; }, Refits);
	TestEqual(TEXT("Built slots of gathered entries only"), Describe(Refits), FString(TEXT("0:0 0:2 3:0 3:4")));

	// Slots already updated this frame are left out.
	SelectRayTracingRefitCandidates(Entries, [](const FSkinningCacheSlotRef& Ref) { return Ref.EntryIndex == 0 && Ref.Slot == 2; }, Refits);
	TestEqual(TEXT("Already updated this frame"), Describe(Refits), FString(TEXT("0:0 3:0 3:4")));

	SelectRayTracingRefitCandidates(Entries, [](const FSkinningCacheSlotRef&) { return true; }, Refits);
	TestTrue(TEXT("Second render of a frame: nothing"), Refits.IsEmpty());

	SelectRayTracingRefitCandidates({}, [](const FSkinningCacheSlotRef&) { return false; }, Refits);
	TestTrue(TEXT("No entries"), Refits.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingUpdaterTest,
	"System.Renderer.SkinningCache.Updater",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace UE::SkinningRayTracingSelectionTests
{
	/** Fake cache and manager: slot bits and a per-slot LastUpdatedFrame the "manager" stamps. */
	struct FFakeFrame
	{
		TBitArray<> Active;
		TBitArray<> Built;
		TArray<uint64> LastUpdatedFrame;
		uint64 Frame = 100;
		bool bGatheredThisFrame = true;
		FSkinningCacheRayTracingPendingBuilds PendingBuilds;

		explicit FFakeFrame(std::initializer_list<int32> ActiveSlots)
			: Active(MakeBits(ActiveSlots, 8))
			, Built(false, 8)
		{
			LastUpdatedFrame.SetNumZeroed(8);
		}

		TArray<FSkinningCacheRayTracingEntrySlots> Entries() const
		{
			return { MakeEntry(Active, Built, 100, bGatheredThisFrame) };
		}

		/** Scene update. */
		void Decide(uint64 Cap)
		{
			PendingBuilds.Select(Entries(), Cap, Frame);
		}

		/** One render: requests, first NumGranted refits granted, skin list returned. */
		FString Render(int32 NumGranted, int32* OutNumDuplicates = nullptr, FString* OutSkipped = nullptr)
		{
			const TArray<FSkinningCacheSlotRef> Builds(PendingBuilds.GetSlots());
			FSkinningCacheSlotRefArray Refits;
			const int32 NumDuplicates = SelectRayTracingRefitCandidates(Entries(), [this](const FSkinningCacheSlotRef& Ref) { return LastUpdatedFrame[Ref.Slot] == Frame; }, Refits);

			if (OutNumDuplicates)
			{
				*OutNumDuplicates = NumDuplicates;
			}

			const TArray<FSkinningCacheSlotRef> Granted(MakeArrayView(Refits).Left(FMath::Min(NumGranted, Refits.Num())));
			if (OutSkipped)
			{
				*OutSkipped = Describe(MakeArrayView(Refits).RightChop(Granted.Num()));
			}

			if (Builds.IsEmpty() && Granted.IsEmpty())
			{
				return FString();
			}

			FSkinningCacheSlotRefArray Slots;
			TArray<FSkinningCacheSkinDispatch, SceneRenderingAllocator> SkinDispatches;
			MakeSkinDispatches(Builds, Granted, [](const FSkinningCacheSlotRef& Ref) { return int32(Ref.Slot / 4); }, Slots, SkinDispatches);

			for (const FSkinningCacheSlotRef& Ref : Slots)
			{
				LastUpdatedFrame[Ref.Slot] = Frame;
			}
			for (const FSkinningCacheSlotRef& Ref : Builds)
			{
				Built[Ref.Slot] = true;
			}
			PendingBuilds.Commit(Frame);
			return Describe(Slots);
		}
	};
}

bool FSkinningRayTracingUpdaterTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingSelectionTests;

	{
		FFakeFrame Fake({ 0, 1, 2, 5 });
		Fake.Decide(0);
		TestEqual(TEXT("Pending: every unbuilt active slot"), Describe(Fake.PendingBuilds.GetSlots()), FString(TEXT("0:0 0:1 0:2 0:5")));
		TestEqual(TEXT("First render skins exactly the builds"), Fake.Render(99), FString(TEXT("0:0 0:1 0:2 0:5")));
		TestTrue(TEXT("Pending consumed"), Fake.PendingBuilds.GetSlots().IsEmpty());

		int32 NumDuplicates = 0;
		TestEqual(TEXT("Second render in the same frame skins nothing"), Fake.Render(99, &NumDuplicates), FString());
		TestEqual(TEXT("Second render: every built slot was a duplicate"), NumDuplicates, 4);

		// Next frame: refits; the manager grants two of four.
		++Fake.Frame;
		Fake.Decide(0);
		FString Skipped;
		TestEqual(TEXT("Skin set == granted refits"), Fake.Render(2, nullptr, &Skipped), FString(TEXT("0:0 0:1")));
		TestEqual(TEXT("Skipped refits produce no skin work"), Skipped, FString(TEXT("0:2 0:5")));
		TestEqual(TEXT("A later render of the frame offers only the skipped ones"), Fake.Render(99), FString(TEXT("0:2 0:5")));

		++Fake.Frame;
		Fake.bGatheredThisFrame = false;
		TestEqual(TEXT("Not gathered: no refits"), Fake.Render(99), FString());
	}

	{
		// Cap of one slot; a scene update without a render keeps the selection.
		FFakeFrame Fake({ 0, 1, 2 });
		Fake.Decide(100);
		TestEqual(TEXT("Cap: one slot"), Describe(Fake.PendingBuilds.GetSlots()), FString(TEXT("0:0")));
		Fake.Decide(100);
		TestEqual(TEXT("Render-less scene update: same selection"), Describe(Fake.PendingBuilds.GetSlots()), FString(TEXT("0:0")));
		TestEqual(TEXT("Render-less scene update: cursor kept"), Fake.PendingBuilds.GetCursor(), 0);
		TestTrue(TEXT("Render-less scene update: nothing built"), Fake.Built.CountSetBits() == 0);

		TestEqual(TEXT("Render builds the selection"), Fake.Render(0), FString(TEXT("0:0")));

		// A second scene update and render in the same frame builds nothing more.
		Fake.Decide(100);
		TestTrue(TEXT("Per-frame cap: nothing selected after this frame's batch"), Fake.PendingBuilds.GetSlots().IsEmpty());
		TestEqual(TEXT("Per-frame cap: second render builds nothing"), Fake.Render(0), FString());
		++Fake.Frame;
		Fake.Decide(100);
		TestEqual(TEXT("Next slot, refits not granted"), Fake.Render(0), FString(TEXT("0:1")));
	}

	{
		// Entry removal and shrink after selection.
		FFakeFrame Fake({ 0, 1, 5, 6 });
		Fake.Decide(0);
		Fake.PendingBuilds.RemoveSlots(0, 5);
		TestEqual(TEXT("Shrink drops pending slots past the new count"), Describe(Fake.PendingBuilds.GetSlots()), FString(TEXT("0:0 0:1")));
		Fake.PendingBuilds.RemoveSlots(1, 0);
		TestEqual(TEXT("Other entries are unaffected"), Describe(Fake.PendingBuilds.GetSlots()), FString(TEXT("0:0 0:1")));
		Fake.PendingBuilds.RemoveSlots(0, 0);
		TestTrue(TEXT("Removal drops all of the entry's pending slots"), Fake.PendingBuilds.GetSlots().IsEmpty());
		TestEqual(TEXT("Removal leaves the cursor"), Fake.PendingBuilds.GetCursor(), 0);
	}

	{
		// The cap stops inside an entry: the next entry is next.
		const TBitArray<> Active0 = MakeBits({ 0, 1, 2 }, 8);
		const TBitArray<> Active1 = MakeBits({ 0 }, 8);
		const TBitArray<> None8 = MakeBits({}, 8);
		FSkinningCacheRayTracingPendingBuilds PendingBuilds;
		PendingBuilds.Select({ MakeEntry(Active0, None8, 100), MakeEntry(Active1, None8, 100) }, 200, 7);
		TestEqual(TEXT("Cap inside an entry: first two slots"), Describe(PendingBuilds.GetSlots()), FString(TEXT("0:0 0:1")));
		PendingBuilds.Commit(7);
		TestEqual(TEXT("Cap inside an entry: next entry next"), PendingBuilds.GetCursor(), 1);

		// The selected entry went away before the render: nothing built, cursor kept.
		FSkinningCacheRayTracingPendingBuilds Removed;
		Removed.Select({ MakeEntry(Active0, None8, 100), MakeEntry(Active1, None8, 100) }, 200, 8);
		Removed.RemoveSlots(0, 0);
		Removed.Commit(8);
		TestEqual(TEXT("Nothing built: cursor kept"), Removed.GetCursor(), 0);
		Removed.Select({ MakeEntry(Active0, None8, 100), MakeEntry(Active1, None8, 100) }, 200, 8);
		TestFalse(TEXT("Nothing built: the frame's batch is still available"), Removed.GetSlots().IsEmpty());
	}

	{
		// Slots round trip through FRayTracingExternalUpdateRequest::UserData.
		const FSkinningCacheSlotRef Ref{ 70000, 0x89ABCDEFu };
		TestTrue(TEXT("UserData round trip"), UnpackSlotRef(PackSlotRef(Ref)) == Ref);
		TestTrue(TEXT("UserData round trip, entry 0"), UnpackSlotRef(PackSlotRef({ 0, 5 })) == FSkinningCacheSlotRef{ 0, 5 });
	}

	{
		// One skin dispatch per entry and page (four slots per page here).
		const TArray<FSkinningCacheSlotRef> Builds = { { 1, 6 }, { 0, 1 } };
		const TArray<FSkinningCacheSlotRef> Refits = { { 0, 5 }, { 1, 2 }, { 0, 0 } };
		FSkinningCacheSlotRefArray Slots;
		TArray<FSkinningCacheSkinDispatch, SceneRenderingAllocator> SkinDispatches;
		MakeSkinDispatches(Builds, Refits, [](const FSkinningCacheSlotRef& Ref) { return int32(Ref.Slot / 4); }, Slots, SkinDispatches);
		TestEqual(TEXT("SkinDispatches: slots grouped by entry and page"), Describe(Slots), FString(TEXT("0:0 0:1 0:5 1:2 1:6")));
		TestEqual(TEXT("SkinDispatches: one per entry and page"), SkinDispatches.Num(), 4);
		TestTrue(TEXT("SkinDispatches: ranges"), SkinDispatches.Num() == 4 && SkinDispatches[0].FirstSlot == 0 && SkinDispatches[0].NumSlots == 2 && SkinDispatches[1].NumSlots == 1 && SkinDispatches[3].FirstSlot == 4);

		MakeSkinDispatches({}, {}, [](const FSkinningCacheSlotRef&) { return 0; }, Slots, SkinDispatches);
		TestTrue(TEXT("SkinDispatches: empty"), Slots.IsEmpty() && SkinDispatches.IsEmpty());
	}

	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
