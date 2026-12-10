// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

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

	// The events of one run of the test. The update that is held shares them with the test, which can stop waiting for
	// that update before the update is done with them.
	struct FUpdateHold
	{
		FSharedEventRef UpdateHeldEvent{EEventMode::ManualReset};
		FSharedEventRef ReleaseUpdateEvent{EEventMode::ManualReset};
	};
	static FCriticalSection UpdateHoldLock;
	static TSharedPtr<FUpdateHold> UpdateHold;

	static void OnTraceUpdate()
	{
		if (UpdatesInCallback.fetch_add(1) > 0)
		{
			bUpdatesOverlapped = true;
		}

		// Only the update that takes the flag uses the events, so a call that comes after the test needs neither.
		if (bHoldNextUpdate.exchange(false))
		{
			TSharedPtr<FUpdateHold> Hold;
			{
				FScopeLock Lock(&UpdateHoldLock);
				Hold = UpdateHold;
			}
			if (Hold)
			{
				Hold->UpdateHeldEvent->Trigger();
				Hold->ReleaseUpdateEvent->Wait(10 * 1000);
			}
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

	const TSharedRef<FUpdateHold> Hold = MakeShared<FUpdateHold>();
	{
		FScopeLock Lock(&UpdateHoldLock);
		UpdateHold = Hold;
	}
	UpdatesInCallback = 0;
	bUpdatesOverlapped = false;
	bHoldNextUpdate = true;

	// The engine clears the update callback once it is initialized, and the test clears it again at the end.
	UE::Trace::SetUpdateCallback(&OnTraceUpdate);

	const bool bUpdateHeld = Hold->UpdateHeldEvent->Wait(5 * 1000);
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
	Hold->ReleaseUpdateEvent->Trigger();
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

	{
		FScopeLock Lock(&UpdateHoldLock);
		UpdateHold.Reset();
	}

	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

// A snapshot taken while the process traces leaves that trace alone. The snapshot closes its handle as a connection's,
// which called the trace's close callback: FTraceAuxiliary then forgot where the trace goes, reporting no trace, and
// broadcast OnClosed, while the trace went on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceLogSnapshotKeepsTraceTest, "UnrealInsights.UnitTest.TraceLog.Snapshot.KeepsTrace", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTraceLogSnapshotKeepsTraceTest::RunTest(const FString& Parameters)
{
	if (FTraceAuxiliary::IsConnected())
	{
		AddInfo(TEXT("This process traces already; the test, which starts a trace of its own, does not apply."));
		return true;
	}

	// A snapshot writes the tail, and none is written without one (Writer_WriteSnapshot).
	if (!UE::Trace::IsTailing())
	{
		AddInfo(TEXT("This process's TraceLog keeps no trace tail, which a snapshot writes; the test does not apply."));
		return true;
	}

	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Tests") / TEXT("TraceLogSnapshot") / FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Folder, true);
	constexpr uint32 MaxTailSize = 1 << 20;

	// OnClosed is broadcast from the thread that closes the connection: the worker's, or this one.
	std::atomic<int32> ClosedCount{0};
	const FDelegateHandle ClosedHandle = FTraceAuxiliary::OnClosed.AddLambda([&ClosedCount]() { ++ClosedCount; });
	auto WaitFor = [](TFunctionRef<bool()> Condition)
	{
		const double Start = FPlatformTime::Seconds();
		while (!Condition() && FPlatformTime::Seconds() - Start < 5.0)
		{
			// The worker thread's updates make and close the trace's connection; without one, this thread's do.
			UE::Trace::Update();
			FPlatformProcess::Sleep(0.01f);
		}
		return Condition();
	};

	// No channel is changed: the trace carries what this process traces.
	const bool bStarted = FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::File, *(Folder / TEXT("Trace.utrace")), nullptr);
	TestTrue(TEXT("A trace to a file starts"), bStarted);
	// The next update makes the trace's connection. The trace is this test's only while FTraceAuxiliary gives its file
	// (with -tracefiletimestamps, its name with the time): a trace that another start made instead is left alone.
	const bool bTracing = bStarted && WaitFor([]() { return UE::Trace::IsTracing(); });
	const FString Destination = FTraceAuxiliary::GetTraceDestinationString();
	const bool bOwnTrace = bStarted && FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Destination), Folder);
	TestTrue(TEXT("The trace's connection is made, to the test's file"), bTracing && bOwnTrace);
	if (bTracing && bOwnTrace)
	{
		TestTrue(TEXT("A snapshot is written while the trace runs"), FTraceAuxiliary::WriteSnapshot(*(Folder / TEXT("Snapshot.utrace")), MaxTailSize));
		TestEqual(TEXT("The snapshot broadcasts no OnClosed"), ClosedCount.load(), 0);
		TestEqual(TEXT("FTraceAuxiliary still knows where the trace goes"), FTraceAuxiliary::GetTraceDestinationString(), Destination);
		TestTrue(TEXT("and still reports a trace to a file"), FTraceAuxiliary::GetConnectionType() == FTraceAuxiliary::EConnectionType::File);
		TestTrue(TEXT("The trace goes on"), UE::Trace::IsTracing());
	}
	if (bOwnTrace)
	{
		// A stop fails while a connection is pending (Writer_Stop): it gets tries until it is taken, or the trace has ended.
		bool bStopped = false;
		const double StopStart = FPlatformTime::Seconds();
		while (!(bStopped = FTraceAuxiliary::Stop()) && UE::Trace::IsTracing() && FPlatformTime::Seconds() - StopStart < 5.0)
		{
			UE::Trace::Update();
			FPlatformProcess::Sleep(0.01f);
		}
		if (bTracing)
		{
			TestTrue(TEXT("The trace's stop is taken"), bStopped);
			TestTrue(TEXT("The trace ends at its stop"), WaitFor([]() { return !UE::Trace::IsTracing(); }));
			TestTrue(TEXT("and its end broadcasts OnClosed, once"), WaitFor([&ClosedCount]() { return ClosedCount.load() >= 1; }) && ClosedCount.load() == 1);
		}
	}
	FTraceAuxiliary::OnClosed.Remove(ClosedHandle);

	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

} // namespace UE::Trace::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
