// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureAsyncCallTracker.h"

#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Tasks/Task.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCaptureAsyncCallTracker_AddAndRemove,
	"CaptureManager.AsyncCallTracker.AddAndRemove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCaptureAsyncCallTracker_AddAndRemove::RunTest(const FString& InParameters)
{
	FCaptureAsyncCallTracker Tracker;
	int32 First = 0;
	int32 Second = 0;

	TestTrue(TEXT("A call is recorded"), Tracker.Add(&First, TEXT("First"), []() {}));
	TestTrue(TEXT("Another call is recorded"), Tracker.Add(&Second, TEXT("Second"), []() {}));
	TestEqual(TEXT("Both are running"), Tracker.Num(), 2);

	Tracker.Remove(&First);
	Tracker.Remove(&First);
	TestEqual(TEXT("Removing twice removes once"), Tracker.Num(), 1);

	Tracker.Remove(&Second);
	TestEqual(TEXT("None is running"), Tracker.Num(), 0);

	Tracker.CancelAllAndWait();
	TestFalse(TEXT("With nothing running, CancelAllAndWait returns and refuses new calls"), Tracker.Add(&First, TEXT("Late"), []() {}));
	TestEqual(TEXT("A refused call is not recorded"), Tracker.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCaptureAsyncCallTracker_CancelAllAndWait,
	"CaptureManager.AsyncCallTracker.CancelAllAndWait",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCaptureAsyncCallTracker_CancelAllAndWait::RunTest(const FString& InParameters)
{
	FCaptureAsyncCallTracker Tracker;
	std::atomic<bool> bCancelRequested = false;
	std::atomic<bool> bWorkerFinished = false;
	int32 Key = 0;

	// A worker that runs until it is canceled, then finishes, as the async calls do.
	TestTrue(TEXT("The worker's call is recorded"), Tracker.Add(&Key, TEXT("Worker"), [&bCancelRequested]() { bCancelRequested = true; }));
	UE::Tasks::FTask Worker = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Tracker, &bCancelRequested, &bWorkerFinished, &Key]()
	{
		while (!bCancelRequested)
		{
			FPlatformProcess::Sleep(0.01f);
		}

		// Some work after the cancel is seen, as a worker finishing its current step.
		FPlatformProcess::Sleep(0.2f);
		bWorkerFinished = true;
		Tracker.Remove(&Key);
	});

	Tracker.CancelAllAndWait(FTimespan::FromSeconds(1.0));

	TestTrue(TEXT("The worker was asked to stop"), bCancelRequested.load());
	TestTrue(TEXT("CancelAllAndWait returned only once the worker had finished"), bWorkerFinished.load());
	TestEqual(TEXT("Nothing is left running"), Tracker.Num(), 0);
	TestFalse(TEXT("A call started afterwards is refused"), Tracker.Add(&Key, TEXT("Late"), []() {}));

	Worker.Wait();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
