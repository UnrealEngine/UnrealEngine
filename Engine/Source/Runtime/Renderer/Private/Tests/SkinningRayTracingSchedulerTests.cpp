// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/SkinningRayTracingCache.h"

namespace UE::SkinningRayTracingSchedulerTests
{
	using FEntry = FSkinningRayTracingScheduler::FEntry;
	using FWork = FSkinningRayTracingScheduler::FWork;

	static TBitArray<> MakeBits(std::initializer_list<int32> Slots, int32 NumSlots)
	{
		TBitArray<> Bits(false, NumSlots);
		for (int32 Slot : Slots)
		{
			Bits[Slot] = true;
		}
		return Bits;
	}

	static FEntry MakeEntry(const TBitArray<>& ActiveBits, const TBitArray<>& BuiltBits, uint32 NumTrianglesPerSlot, bool bGathered)
	{
		FEntry Entry;
		Entry.ActiveBits = &ActiveBits;
		Entry.BuiltBits = &BuiltBits;
		Entry.NumTrianglesPerSlot = NumTrianglesPerSlot;
		Entry.bGathered = bGathered;
		return Entry;
	}

	/** "E:S" per item, with a trailing '*' for initial builds, e.g. "0:3* 2:1". */
	static FString Describe(TConstArrayView<FWork> Work)
	{
		TArray<FString> Items;
		for (const FWork& Item : Work)
		{
			Items.Add(FString::Printf(TEXT("%d:%u%s"), Item.EntryIndex, Item.Slot, Item.bInitialBuild ? TEXT("*") : TEXT("")));
		}
		return FString::Join(Items, TEXT(" "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingSchedulerTest,
	"System.Renderer.SkinningRayTracingCache.Scheduler",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingSchedulerTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingSchedulerTests;

	{
		// Entry 0: slots 0, 1, 3 active, none built. Entry 2: slots 2, 9 active and built.
		const TBitArray<> Active0 = MakeBits({ 0, 1, 3 }, 16);
		const TBitArray<> None16 = MakeBits({}, 16);
		const TBitArray<> Active2 = MakeBits({ 2, 9 }, 16);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Active0, None16, 100, true), FEntry(), MakeEntry(Active2, Active2, 100, true) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);
		TestEqual(TEXT("Unbuilt active slots are built first, then built ones refit; inactive and removed entries skipped"), Describe(Work), FString(TEXT("0:0* 0:1* 0:3* 2:2 2:9")));
	}

	{
		const TBitArray<> Active = MakeBits({ 0, 1, 2, 3, 4 }, 8);
		const TBitArray<> Built = MakeBits({ 3, 4 }, 8);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Active, Built, 100, true) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 250, Work);
		TestEqual(TEXT("Builds consume the budget first, in whole slots"), Describe(Work), FString(TEXT("0:0* 0:1*")));
	}

	{
		// Round-robin across entries over three frames: entry 0 slots 0-2, entry 1 slots 0-1, 2 slots per frame.
		const TBitArray<> Three = MakeBits({ 0, 1, 2 }, 4);
		const TBitArray<> Two = MakeBits({ 0, 1 }, 4);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Three, Three, 100, true), MakeEntry(Two, Two, 100, true) };
		TArray<FWork> Work;

		Scheduler.Schedule(Entries, 200, Work);
		TestEqual(TEXT("Frame 1 refits the first two slots"), Describe(Work), FString(TEXT("0:0 0:1")));

		Work.Reset();
		Scheduler.Schedule(Entries, 200, Work);
		TestEqual(TEXT("Frame 2 continues across entries"), Describe(Work), FString(TEXT("0:2 1:0")));

		Work.Reset();
		Scheduler.Schedule(Entries, 200, Work);
		TestEqual(TEXT("Frame 3 wraps around"), Describe(Work), FString(TEXT("1:1 0:0")));
	}

	{
		const TBitArray<> Two = MakeBits({ 0, 2 }, 4);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Two, Two, 1000, true) };
		TArray<FWork> Work;

		Scheduler.Schedule(Entries, 10, Work);
		TestEqual(TEXT("An oversized slot is still scheduled"), Describe(Work), FString(TEXT("0:0")));

		Work.Reset();
		Scheduler.Schedule(Entries, 10, Work);
		TestEqual(TEXT("Oversized slots advance one per frame"), Describe(Work), FString(TEXT("0:2")));
	}

	{
		const TBitArray<> Two = MakeBits({ 0, 1 }, 4);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Two, Two, 10, true) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 1000, Work);
		TestEqual(TEXT("Each slot is visited at most once per frame"), Describe(Work), FString(TEXT("0:0 0:1")));
	}

	{
		const TBitArray<> Four = MakeBits({ 0, 1, 2, 3 }, 4);
		FSkinningRayTracingScheduler Scheduler;
		TArray<FEntry> Entries = { MakeEntry(Four, Four, 10, true), MakeEntry(Four, Four, 10, true) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 50, Work);

		Entries[1] = FEntry();
		Work.Reset();
		Scheduler.Schedule(Entries, 50, Work);
		TestEqual(TEXT("Cursor skips removed entries"), Describe(Work), FString(TEXT("0:0 0:1 0:2 0:3")));
	}

	{
		// Entry 0: ungathered, slots 0 and 1 unbuilt. Entry 1: ungathered, built. Entry 2: gathered, slot 0 unbuilt, slot 1 built.
		const TBitArray<> Two = MakeBits({ 0, 1 }, 4);
		const TBitArray<> None = MakeBits({}, 4);
		const TBitArray<> SecondBuilt = MakeBits({ 1 }, 4);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Two, None, 10, false), MakeEntry(Two, Two, 10, false), MakeEntry(Two, SecondBuilt, 10, true) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);
		TestEqual(TEXT("Ungathered entries still build newly active slots but are not refit"), Describe(Work), FString(TEXT("0:0* 0:1* 2:0* 2:1")));
	}

	{
		const TBitArray<> Two = MakeBits({ 0, 1 }, 4);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Two, Two, 10, false) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);
		TestEqual(TEXT("Nothing is forced when only ungathered built slots exist"), Work.Num(), 0);
	}

	{
		// Entry 0 never finishes building (constant demand); entry 1 must still get its turn.
		const TBitArray<> Two = MakeBits({ 0, 1 }, 4);
		const TBitArray<> One = MakeBits({ 0 }, 4);
		const TBitArray<> None = MakeBits({}, 4);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Two, None, 10, true), MakeEntry(One, None, 10, true) };
		TArray<FWork> Work;

		Scheduler.Schedule(Entries, 10, Work);
		TestEqual(TEXT("Frame 1 builds from the first entry"), Describe(Work), FString(TEXT("0:0*")));

		Work.Reset();
		Scheduler.Schedule(Entries, 10, Work);
		TestEqual(TEXT("An entry that ran out of budget yields to the next one"), Describe(Work), FString(TEXT("1:0*")));
	}

	{
		// Slots spanning several words, including the last bit of a word, with a partial last word.
		const TBitArray<> Active = MakeBits({ 31, 64 }, 70);
		const TBitArray<> Built = MakeBits({}, 70);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(Active, Built, 10, true) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);
		TestEqual(TEXT("Bits across words map to their slots"), Describe(Work), FString(TEXT("0:31* 0:64*")));

		// Refits resume mid-array from the cursor, across word boundaries.
		const TArray<FEntry> RefitEntries = { MakeEntry(Active, Active, 10, true) };
		FSkinningRayTracingScheduler RefitScheduler;
		Work.Reset();
		RefitScheduler.Schedule(RefitEntries, 10, Work);
		Work.Reset();
		RefitScheduler.Schedule(RefitEntries, 10, Work);
		TestEqual(TEXT("The refit cursor resumes in a later word"), Describe(Work), FString(TEXT("0:64")));
	}

	{
		const TBitArray<> None = MakeBits({}, 4);
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { MakeEntry(None, None, 10, true) };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);
		TestEqual(TEXT("Entries without active slots get no work"), Work.Num(), 0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
