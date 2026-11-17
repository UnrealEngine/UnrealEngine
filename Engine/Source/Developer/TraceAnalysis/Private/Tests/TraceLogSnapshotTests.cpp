// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include "Trace/Trace.h"

#include <atomic>

namespace UE::Trace::Tests
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// TraceLog snapshots (UE::Trace::WriteSnapshotTo)
//
// A snapshot takes the writer's update lock, which the worker thread's update also takes, and waits up to 1 s for it.
// The test runs in this process's own TraceLog: it holds the worker's update in the update callback, which runs with
// the lock taken.
////////////////////////////////////////////////////////////////////////////////////////////////////

namespace TraceLogSnapshotTestHelpers
{
	// State of the update callback, which TraceLog calls through a plain function pointer.
	static std::atomic<bool> bHoldNextUpdate{false};
	static std::atomic<int32> UpdatesInCallback{0};
	static std::atomic<bool> bUpdatesOverlapped{false};
	static FEvent* UpdateHeldEvent = nullptr;
	static FEvent* ReleaseUpdateEvent = nullptr;

	static void OnTraceUpdate()
	{
		if (UpdatesInCallback.fetch_add(1) > 0)
		{
			bUpdatesOverlapped = true;
		}

		// Only the update that takes the flag uses the events, so a call that comes after the test needs neither.
		if (bHoldNextUpdate.exchange(false))
		{
			UpdateHeldEvent->Trigger();
			ReleaseUpdateEvent->Wait(10 * 1000);
		}

		UpdatesInCallback.fetch_sub(1);
	}
}

// A snapshot that times out waiting for the update lock fails and leaves the lock to its holder: a second snapshot
// waits and fails too, and no other update runs while the holder's does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceLogSnapshotUpdateLockTimeoutTest, "UnrealInsights.UnitTest.TraceLog.Snapshot.UpdateLockTimeout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTraceLogSnapshotUpdateLockTimeoutTest::RunTest(const FString& Parameters)
{
	using namespace TraceLogSnapshotTestHelpers;

	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Tests") / TEXT("TraceLogSnapshot") / FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Folder, true);
	auto SnapshotPath = [&Folder](const TCHAR* Name) { return Folder / Name; };
	constexpr uint32 MaxTailSize = 1 << 20;

	// The process needs a TraceLog with a tail (for snapshots) and a worker thread (for updates off this thread).
	if (!UE::Trace::WriteSnapshotTo(*SnapshotPath(TEXT("Before.utrace")), MaxTailSize))
	{
		AddInfo(TEXT("This process's TraceLog writes no snapshot (no trace tail); the test does not apply."));
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		return true;
	}

	UpdateHeldEvent = FPlatformProcess::GetSynchEventFromPool(true);
	ReleaseUpdateEvent = FPlatformProcess::GetSynchEventFromPool(true);
	UpdatesInCallback = 0;
	bUpdatesOverlapped = false;
	bHoldNextUpdate = true;

	// The engine clears the update callback once it is initialized, and the test clears it again at the end.
	UE::Trace::SetUpdateCallback(&OnTraceUpdate);

	const bool bUpdateHeld = UpdateHeldEvent->Wait(5 * 1000);
	bool bFirstWritten = false;
	bool bSecondWritten = false;
	double SecondSeconds = 0.0;
	if (bUpdateHeld)
	{
		// The worker's update holds the lock: both snapshots wait 1 s for it and fail.
		bFirstWritten = UE::Trace::WriteSnapshotTo(*SnapshotPath(TEXT("First.utrace")), MaxTailSize);
		const double SecondStart = FPlatformTime::Seconds();
		bSecondWritten = UE::Trace::WriteSnapshotTo(*SnapshotPath(TEXT("Second.utrace")), MaxTailSize);
		SecondSeconds = FPlatformTime::Seconds() - SecondStart;
	}

	bHoldNextUpdate = false;
	ReleaseUpdateEvent->Trigger();
	UE::Trace::SetUpdateCallback(nullptr);

	const double WaitStart = FPlatformTime::Seconds();
	while (UpdatesInCallback.load() != 0 && FPlatformTime::Seconds() - WaitStart < 5.0)
	{
		FPlatformProcess::Sleep(0.01f);
	}

	if (bUpdateHeld)
	{
		TestFalse(TEXT("A snapshot fails while the worker's update holds the lock"), bFirstWritten);
		TestFalse(TEXT("A second snapshot fails too: the first one left the lock to its holder"), bSecondWritten);
		TestTrue(TEXT("The second snapshot waited for the lock"), SecondSeconds >= 0.9);
		TestFalse(TEXT("No other update ran while the worker's update held the lock"), bUpdatesOverlapped.load());
		TestEqual(TEXT("The worker's update left the callback"), UpdatesInCallback.load(), 0);
		TestTrue(TEXT("A snapshot is written once the worker's update has released the lock"), UE::Trace::WriteSnapshotTo(*SnapshotPath(TEXT("After.utrace")), MaxTailSize));
	}
	else
	{
		AddInfo(TEXT("TraceLog's update did not run on a worker thread within 5 s; the test does not apply."));
	}

	FPlatformProcess::ReturnSynchEventToPool(UpdateHeldEvent);
	FPlatformProcess::ReturnSynchEventToPool(ReleaseUpdateEvent);
	UpdateHeldEvent = nullptr;
	ReleaseUpdateEvent = nullptr;

	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

} // namespace UE::Trace::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
