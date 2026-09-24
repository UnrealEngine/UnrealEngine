// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/SkinningRayTracingCache.h"

namespace UE::SkinningRayTracingSchedulerTests
{
	using FEntry = FSkinningRayTracingScheduler::FEntry;
	using FWork = FSkinningRayTracingScheduler::FWork;

	static bool IsWork(const FWork& Work, int32 EntryIndex, uint32 FirstSlot, uint32 NumSlots, bool bInitialBuild)
	{
		return Work.EntryIndex == EntryIndex && Work.FirstSlot == FirstSlot && Work.NumSlots == NumSlots && Work.bInitialBuild == bInitialBuild;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningRayTracingSchedulerTest,
	"System.Renderer.SkinningRayTracingCache.Scheduler",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningRayTracingSchedulerTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningRayTracingSchedulerTests;

	{
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { { 3, 0, 100, true }, { 0, 0, 0 }, { 2, 2, 100, true } };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);

		TestEqual(TEXT("Unlimited budget schedules builds and updates"), Work.Num(), 2);
		TestTrue(TEXT("Unbuilt slots are built first"), Work.Num() == 2 && IsWork(Work[0], 0, 0, 3, true));
		TestTrue(TEXT("Built slots are updated and empty entries skipped"), Work.Num() == 2 && IsWork(Work[1], 2, 0, 2, false));
	}

	{
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { { 5, 0, 100, true }, { 4, 4, 100, true } };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 250, Work);

		TestEqual(TEXT("Builds consume the budget first"), Work.Num(), 1);
		TestTrue(TEXT("Only whole slots within the budget are built"), Work.Num() == 1 && IsWork(Work[0], 0, 0, 2, true));
	}

	{
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { { 3, 3, 100, true }, { 2, 2, 100, true } };
		TArray<FWork> Work;

		Scheduler.Schedule(Entries, 200, Work);
		TestTrue(TEXT("Frame 1 updates the first two slots"), Work.Num() == 1 && IsWork(Work[0], 0, 0, 2, false));

		Work.Reset();
		Scheduler.Schedule(Entries, 200, Work);
		TestTrue(TEXT("Frame 2 continues across entries"), Work.Num() == 2 && IsWork(Work[0], 0, 2, 1, false) && IsWork(Work[1], 1, 0, 1, false));

		Work.Reset();
		Scheduler.Schedule(Entries, 200, Work);
		TestTrue(TEXT("Frame 3 wraps around"), Work.Num() == 2 && IsWork(Work[0], 1, 1, 1, false) && IsWork(Work[1], 0, 0, 1, false));
	}

	{
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { { 2, 2, 1000, true } };
		TArray<FWork> Work;

		Scheduler.Schedule(Entries, 10, Work);
		TestTrue(TEXT("An oversized slot is still scheduled"), Work.Num() == 1 && IsWork(Work[0], 0, 0, 1, false));

		Work.Reset();
		Scheduler.Schedule(Entries, 10, Work);
		TestTrue(TEXT("Oversized slots advance one per frame"), Work.Num() == 1 && IsWork(Work[0], 0, 1, 1, false));
	}

	{
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { { 2, 2, 10, true } };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 1000, Work);

		TestTrue(TEXT("Each slot is visited at most once per frame"), Work.Num() == 1 && IsWork(Work[0], 0, 0, 2, false));
	}

	{
		FSkinningRayTracingScheduler Scheduler;
		TArray<FEntry> Entries = { { 4, 4, 10, true }, { 4, 4, 10, true } };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 50, Work);

		Entries[1] = {};
		Work.Reset();
		Scheduler.Schedule(Entries, 50, Work);
		TestTrue(TEXT("Cursor skips removed entries"), Work.Num() == 1 && IsWork(Work[0], 0, 0, 4, false));
	}

	{
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { { 2, 0, 10, false }, { 2, 2, 10, false }, { 2, 1, 10, true } };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);

		TestEqual(TEXT("Inactive entries are neither built nor updated"), Work.Num(), 2);
		TestTrue(TEXT("Active entry builds its remaining slot"), Work.Num() == 2 && IsWork(Work[0], 2, 1, 1, true));
		TestTrue(TEXT("Active entry updates its built slot"), Work.Num() == 2 && IsWork(Work[1], 2, 0, 1, false));
	}

	{
		FSkinningRayTracingScheduler Scheduler;
		const TArray<FEntry> Entries = { { 2, 2, 10, false } };
		TArray<FWork> Work;
		Scheduler.Schedule(Entries, 0, Work);
		TestEqual(TEXT("Nothing is forced when every entry is inactive"), Work.Num(), 0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
