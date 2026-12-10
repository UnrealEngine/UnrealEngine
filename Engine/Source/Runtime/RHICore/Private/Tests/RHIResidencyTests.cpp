// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIResidency.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RHICore::Residency::Tests
{
	struct FMockBackend final : IResidencyBackend
	{
		double Time = 10.0;
		int32 NumRefusals = 0; // Page-ins refused while over-budget paging isn't allowed.
		uint64 NextPaging = 0;
		uint64 CompletedPaging = 0;
		int32 NumPagedIn = 0;
		TArray<void*> Evicted;

		TOptional<uint64> MakeResident(TConstArrayView<void*> Objects, uint64 TotalBytes, bool bAllowOverBudget) override
		{
			if (!bAllowOverBudget && NumRefusals > 0)
			{
				--NumRefusals;
				return {};
			}
			NumPagedIn += Objects.Num();
			return ++NextPaging;
		}

		void Evict(TConstArrayView<void*> Objects) override { Evicted.Append(Objects); }
		uint64 GetCompletedPagingValue() const override { return CompletedPaging; }
		double GetSeconds() const override { return Time; }
	};

	static void* MockObject(UPTRINT Index)
	{
		return reinterpret_cast<void*>(Index);
	}

	static uint64 PrepareOne(FResidencyTracker& Tracker, uint32 Queue, FPageableId Id, uint64 FenceValue)
	{
		FResidencySet Set;
		Set.Add(Id);
		const FResidencySet* SetPtr = &Set;
		return Tracker.Prepare(Queue, MakeArrayView(&SetPtr, 1), FenceValue);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIResidencyTrimTest, "System.RHI.Residency.Trim",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIResidencyTrimTest::RunTest(const FString&)
{
	using namespace UE::RHICore::Residency;
	using namespace UE::RHICore::Residency::Tests;

	FMockBackend Backend;
	FResidencyTracker Tracker(Backend, 2);
	const FPageableId A = Tracker.Register({ MockObject(1), 100 });
	const FPageableId B = Tracker.Register({ MockObject(2), 100 });
	const FPageableId C = Tracker.Register({ MockObject(3), 100 });
	const FPageableId D = Tracker.Register({ MockObject(4), 100 });

	// Age order D, A, C, B differs from registration order.
	PrepareOne(Tracker, 0, D, 1);
	Backend.Time = 11.0;
	PrepareOne(Tracker, 0, A, 5);
	Backend.Time = 12.0;
	PrepareOne(Tracker, 1, C, 1);
	Backend.Time = 13.0;
	PrepareOne(Tracker, 1, B, 1);

	// 200 bytes over target. A is still in flight on queue 0, though queue 1 is past its fence value.
	Backend.Time = 20.0;
	Tracker.SetCompletedFenceValue(0, 4);
	Tracker.SetCompletedFenceValue(1, 10);
	Tracker.SetMemoryInfo(1000, 1150, Tracker.GetUsageDelta());
	Tracker.Tick();
	TestTrue(TEXT("Evicts the oldest idle pageables, only as many as needed"), Backend.Evicted.Num() == 2 && Backend.Evicted.Contains(MockObject(3)) && Backend.Evicted.Contains(MockObject(4)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIResidencyPagingWaitTest, "System.RHI.Residency.PagingWait",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIResidencyPagingWaitTest::RunTest(const FString&)
{
	using namespace UE::RHICore::Residency;
	using namespace UE::RHICore::Residency::Tests;

	FMockBackend Backend;
	FResidencyTracker Tracker(Backend, 3);
	const FPageableId A = Tracker.Register({ MockObject(1), 100, false });

	FResidencySet Set0;
	FResidencySet Set1;
	Set0.Add(A);
	Set1.Add(A);
	TestEqual(TEXT("Page-in waits"), Tracker.Prepare(0, { &Set0, &Set1 }, 1), uint64(1));
	TestEqual(TEXT("Paged in once across sets"), Backend.NumPagedIn, 1);
	TestEqual(TEXT("Another queue waits for the same page-in"), PrepareOne(Tracker, 1, A, 1), uint64(1));
	TestEqual(TEXT("A queue waits once"), PrepareOne(Tracker, 0, A, 2), NoPagingWait);
	Backend.CompletedPaging = 1;
	TestEqual(TEXT("No wait once paging completed"), PrepareOne(Tracker, 2, A, 1), NoPagingWait);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIResidencyPageInRefusedTest, "System.RHI.Residency.PageInRefused",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIResidencyPageInRefusedTest::RunTest(const FString&)
{
	using namespace UE::RHICore::Residency;
	using namespace UE::RHICore::Residency::Tests;

	FMockBackend Backend;
	FResidencyTracker Tracker(Backend, 1);
	const FPageableId A = Tracker.Register({ MockObject(1), 100 });
	const FPageableId B = Tracker.Register({ MockObject(2), 100, false });
	const FPageableId C = Tracker.Register({ MockObject(3), 100, false });

	PrepareOne(Tracker, 0, A, 1);
	Tracker.SetCompletedFenceValue(0, 1);

	// Idle long enough for page-in trimming, not for regular trimming.
	Backend.Time = 10.3;
	Backend.NumRefusals = 1;
	PrepareOne(Tracker, 0, B, 2);
	TestTrue(TEXT("Refused page-in evicts idle memory"), Backend.Evicted == TArray<void*>{ MockObject(1) });
	TestEqual(TEXT("Retry fits the budget"), Tracker.GetStats().NumOverBudget, 0u);

	// B is done on the GPU, so only the page-in grace period keeps it.
	Backend.Time = 10.4;
	Tracker.SetCompletedFenceValue(0, 2);
	Backend.NumRefusals = MAX_int32;
	PrepareOne(Tracker, 0, C, 3);
	TestEqual(TEXT("Recently used memory kept"), Backend.Evicted.Num(), 1);
	TestEqual(TEXT("Nothing idle: paged in over budget"), Tracker.GetStats().NumOverBudget, 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIResidencyUsageDeltaTest, "System.RHI.Residency.UsageDelta",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIResidencyUsageDeltaTest::RunTest(const FString&)
{
	using namespace UE::RHICore::Residency;
	using namespace UE::RHICore::Residency::Tests;

	FMockBackend Backend;
	FResidencyTracker Tracker(Backend, 1);
	const FPageableId A = Tracker.Register({ MockObject(1), 100, false });

	// The OS query misses a page-in that runs while it is in flight.
	const int64 UsageDeltaAtQuery = Tracker.GetUsageDelta();
	PrepareOne(Tracker, 0, A, 1);
	Tracker.SetMemoryInfo(1000, 500, UsageDeltaAtQuery);
	TestEqual(TEXT("Page-in after the query is kept"), Tracker.GetUsageDelta(), int64(100));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIResidencyUnregisterTest, "System.RHI.Residency.Unregister",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIResidencyUnregisterTest::RunTest(const FString&)
{
	using namespace UE::RHICore::Residency;
	using namespace UE::RHICore::Residency::Tests;

	FMockBackend Backend;
	FResidencyTracker Tracker(Backend, 1);
	const FPageableId A = Tracker.Register({ MockObject(1), 100 });
	Tracker.Register({ MockObject(2), 100 });
	Tracker.Register({ MockObject(3), 100 });
	Tracker.Tick();

	// A pending unregister would remove a pageable registered under a recycled ID.
	Tracker.Unregister(A);
	const FPageableId D = Tracker.Register({ MockObject(4), 100 });
	TestNotEqual(TEXT("Not recycled before drain"), D, A);
	Tracker.Tick();

	// D moved into A's slot; unregistering it must not remove E instead.
	Tracker.Register({ MockObject(5), 100 });
	Tracker.Tick();
	Tracker.Unregister(D);
	Tracker.Tick();

	Backend.Time = 20.0;
	Tracker.SetEvictIdle(true);
	Tracker.Tick();
	TestTrue(TEXT("Remaining pageables still tracked"), Backend.Evicted.Num() == 3 && Backend.Evicted.Contains(MockObject(5)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
