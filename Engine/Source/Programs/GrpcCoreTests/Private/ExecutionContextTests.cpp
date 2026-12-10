// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Tests for the game-thread IGrpcExecutionContext (Post / AddTimer / CancelTimer) that call
// completions and deadlines run on.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Async/Async.h"
#include "TestWorkerThread.h"
#include "Containers/BackgroundableTicker.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "GrpcCore/GrpcCalls.h"
#include "GrpcCore/GrpcExecutionContext.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "GrpcCore/GrpcExecutionContextInternal.h"

#include "GrpcTestUtils.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>

using namespace UE::Grpc;

namespace
{
	// The context clock also counts real time between ticks (as part of the next tick: a timer armed late in a frame is
	// not aged by the part of the frame before it), and a test runner can spend tens to hundreds of milliseconds between
	// the previous test's last tick and this test's first line (consoles log through the host). A test that
	// fast-forwards a timer with synthetic deltas arms it right after a tick, so only its own deltas count.
	void TickBoundary()
	{
		FTSBackgroundableTicker::GetCoreTicker().Tick(0.0f);
	}
}

TEST_CASE("Grpc::GameThreadContext runs posted tasks in FIFO order on the game thread", "[ExecutionContext]")
{
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	CHECK(Context->IsCurrent());

	TArray<int32> Order;
	bool bAllOnGameThread = true;
	for (int32 Index = 1; Index <= 3; ++Index)
	{
		Context->Post([&Order, &bAllOnGameThread, Index]()
		{
			bAllOnGameThread &= IsInGameThread();
			Order.Add(Index);
		});
	}
	CHECK(Order.Num() == 0); // nothing runs until the ticker ticks
	FTSTicker::GetCoreTicker().Tick(1.0f / 60.0f);

	CHECK(Order == TArray<int32>({1, 2, 3}));
	CHECK(bAllOnGameThread);
}

TEST_CASE("Grpc::GameThreadContext runs tasks posted from a worker thread", "[ExecutionContext]")
{
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	TAtomic<bool> bRan{false};
	TAtomic<bool> bOnGameThread{false};
	TFuture<void> Worker = UE::Grpc::TestThreads::RunOnTestThread([Context, &bRan, &bOnGameThread]()
	{
		CHECK_FALSE(Context->IsCurrent());
		Context->Post([&bRan, &bOnGameThread]()
		{
			bOnGameThread = IsInGameThread();
			bRan = true;
		});
	});
	Worker.Wait();
	for (int32 Tick = 0; Tick < 100 && !bRan; ++Tick)
	{
		FTSTicker::GetCoreTicker().Tick(1.0f / 60.0f);
	}
	CHECK(bRan.Load());
	CHECK(bOnGameThread.Load());
}

TEST_CASE("Grpc::GameThreadContext fires a timer once after its delay and not after CancelTimer", "[ExecutionContext]")
{
	FScopedGameThreadTestClock TestClock; // fast-forwards timers with synthetic tick deltas
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	int32 Fired = 0;
	int32 CancelledFired = 0;
	TickBoundary();
	const FGrpcTimerHandle Handle = Context->AddTimer(0.5, [&Fired]() { ++Fired; });
	const FGrpcTimerHandle Cancelled = Context->AddTimer(0.5, [&CancelledFired]() { ++CancelledFired; });
	CHECK(Handle.IsValid());
	CHECK(Cancelled.Id != Handle.Id);
	Context->CancelTimer(Cancelled);

	FTSTicker::GetCoreTicker().Tick(0.2f);
	CHECK(Fired == 0);
	FTSTicker::GetCoreTicker().Tick(0.2f);
	CHECK(Fired == 0);
	FTSTicker::GetCoreTicker().Tick(0.2f);
	CHECK(Fired == 1);
	FTSTicker::GetCoreTicker().Tick(1.0f);
	CHECK(Fired == 1);
	CHECK(CancelledFired == 0);
	Context->CancelTimer(Handle); // already fired: no-op
}

TEST_CASE("Grpc::GameThreadContext keeps running when only the backgroundable ticker ticks", "[ExecutionContext]")
{
	FScopedGameThreadTestClock TestClock; // fast-forwards timers with synthetic tick deltas
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	int32 Posted = 0;
	int32 TimerFired = 0;
	TickBoundary();
	Context->Post([&Posted]() { ++Posted; });
	Context->AddTimer(0.1, [&TimerFired]() { ++TimerFired; });

	FTSBackgroundableTicker::GetCoreTicker().Tick(0.2f);
	CHECK(Posted == 1);
	CHECK(TimerFired == 1);
}

TEST_CASE("Grpc::GameThreadContext shutdown delivers queued tasks, drops timers, then drops new work on the caller", "[ExecutionContext]")
{
	struct FRestart
	{
		~FRestart() { RestartGameThreadExecutionContext(); }
	} Restart;

	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	int32 Ran = 0;
	Context->Post([&Ran]() { ++Ran; });
	Context->Post([&Ran, Context]()
	{
		++Ran;
		Context->Post([&Ran]() { ++Ran; }); // posted during the shutdown drain: still delivered
	});
	int32 TimerFired = 0;
	CHECK(Context->AddTimer(100.0, [&TimerFired]() { ++TimerFired; }).IsValid());

	ShutdownGameThreadExecutionContext();
	CHECK(Ran == 3);

	// After shutdown a posted task is destroyed at once on the caller: a dropped-task-aware task runs its
	// dropped path there (so a promise it owns is fulfilled now, not broken at static teardown).
	bool bRun = false;
	bool bDropped = false;
	Context->Post(UE::Grpc::Private::MakeContextTask([&bRun]() { bRun = true; }, [&bDropped]() { bDropped = true; }));
	CHECK(bDropped);
	CHECK_FALSE(bRun);
	CHECK_FALSE(Context->AddTimer(0.0, []() {}).IsValid());

	FTSBackgroundableTicker::GetCoreTicker().Tick(200.0f);
	CHECK(TimerFired == 0); // dropped unfired at shutdown
	CHECK_FALSE(bRun);

	// Test seam: accepting again.
	RestartGameThreadExecutionContext();
	bool bAfter = false;
	Context->Post([&bAfter]() { bAfter = true; });
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.01f);
	CHECK(bAfter);
}

TEST_CASE("Grpc::GameThreadContext drain runs queued tasks now and keeps timers", "[ExecutionContext]")
{
	FScopedGameThreadTestClock TestClock; // fast-forwards timers with synthetic tick deltas
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	int32 Ran = 0;
	int32 TimerFired = 0;
	TickBoundary();
	Context->Post([&Ran]() { ++Ran; });
	Context->Post([&Ran]() { ++Ran; });
	const FGrpcTimerHandle Timer = Context->AddTimer(0.5, [&TimerFired]() { ++TimerFired; });
	CHECK(DrainGameThreadExecutionContext() == 2);
	CHECK(Ran == 2);
	CHECK(TimerFired == 0);
	FTSBackgroundableTicker::GetCoreTicker().Tick(1.0f);
	CHECK(TimerFired == 1);
	CHECK(Ran == 2);
	Context->CancelTimer(Timer); // already fired: no-op
}

TEST_CASE("Grpc::GameThreadContext ages a timer added during a long tick only from when it was added", "[ExecutionContext]")
{
	FScopedGameThreadTestClock TestClock; // fast-forwards timers with synthetic tick deltas
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	Context->Post([]() {}); // make sure the context ticker is registered (it then stays registered)
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.01f); // a tick boundary just before the long frame

	// The long frame: 0.3 s of other game-thread work, then a 0.25 s timer is armed.
	FPlatformProcess::Sleep(0.3f);
	int32 Fired = 0;
	const FGrpcTimerHandle Handle = Context->AddTimer(0.25, [&Fired]() { ++Fired; });

	// The next tick reports the whole long frame as its delta. The timer existed for almost none of it.
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.31f);
	CHECK(Fired == 0);

	// Its own deadline passes (synthetic delta: the virtual-time seam still fast-forwards).
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.5f);
	CHECK(Fired == 1);
	Context->CancelTimer(Handle); // already fired: no-op
}

TEST_CASE("Grpc::GameThreadContext clock does not run backward when a tick delta is shorter than the real time between ticks", "[ExecutionContext]")
{
	FScopedGameThreadTestClock TestClock; // fast-forwards timers with synthetic tick deltas
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	Context->Post([]() {}); // make sure the context ticker is registered (it then stays registered)
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.0f); // tick boundary

	// Real time passes before the timer is armed: the context clock counts it (the timer is armed against it).
	FPlatformProcess::Sleep(0.2f);
	int32 Fired = 0;
	constexpr double Delay = 0.25;
	const double Armed = FPlatformTime::Seconds();
	Context->AddTimer(Delay, [&Fired]() { ++Fired; });

	// A tick delta shorter than that real time (a clamped delta): the clock keeps the time it already counted.
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.05f);
	if (FPlatformTime::Seconds() - Armed < Delay)
	{
		CHECK(Fired == 0);
	}
	// 0.3 s of tick time after the timer was armed: due by the context clock (the real deadline is still ahead
	// unless the machine stalled, which fires it as well). A clock that fell back to the short delta at the first
	// tick would still be 0.15 s short here.
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.3f);
	CHECK(Fired == 1);
}

TEST_CASE("Grpc::GameThreadContext fires a timer by wall clock without synthetic deltas", "[ExecutionContext]")
{
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	int32 Fired = 0;
	constexpr double Delay = 0.2;
	const double Armed = FPlatformTime::Seconds();
	Context->AddTimer(Delay, [&Fired]() { ++Fired; });
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.0f);
	// Only meaningful when the tick really ran before the deadline: a stalled test machine (the process descheduled
	// for longer than Delay) may legitimately fire it here.
	if (FPlatformTime::Seconds() - Armed < Delay)
	{
		CHECK(Fired == 0);
	}
	FPlatformProcess::Sleep(float(Delay) + 0.1f);
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.0f); // no tick time: the absolute (real) deadline passed
	CHECK(Fired == 1);
}

TEST_CASE("Grpc::GameThreadContext does not fire a timer early when tick deltas outrun the wall clock (fixed time step)", "[ExecutionContext]")
{
	// -benchmark / UseFixedTimeStep report a fixed DeltaTime regardless of the real frame time. Production timers fire
	// by the wall clock only: large synthetic deltas without the real time passing must not fire them.
	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	int32 Fired = 0;
	constexpr double Delay = 5.0;
	TickBoundary();
	const double Armed = FPlatformTime::Seconds();
	const FGrpcTimerHandle Handle = Context->AddTimer(Delay, [&Fired]() { ++Fired; });
	for (int32 Tick = 0; Tick < 4; ++Tick)
	{
		FTSBackgroundableTicker::GetCoreTicker().Tick(10.0f);
	}
	if (FPlatformTime::Seconds() - Armed < Delay)
	{
		CHECK(Fired == 0);
	}
	Context->CancelTimer(Handle);
}

TEST_CASE("Grpc::GameThreadContext registers one ticker delegate when worker posts race shutdown and restart", "[ExecutionContext]")
{
	GrpcTest::FScopedLogSuppression QuietShutdownRace(LogGrpcCore); // the shutdown race logs this Warning on purpose
	FScopedGameThreadTestClock TestClock; // fast-forwards timers with synthetic tick deltas
	struct FRestart
	{
		~FRestart() { RestartGameThreadExecutionContext(); }
	} Restart;

	TSharedRef<IGrpcExecutionContext> Context = GetGameThreadExecutionContext();
	std::atomic<bool> bStop{false};
	std::atomic<int32> Posted{0};
	// A worker keeps posting (each Post that finds no registered delegate registers one, outside the lock) while the
	// game thread shuts the context down and restarts it. A registration that raced a shutdown must not survive as a
	// second delegate next to the one registered after the restart.
	TFuture<void> Worker = UE::Grpc::TestThreads::RunOnTestThread([Context, &bStop, &Posted]()
	{
		while (!bStop.load())
		{
			Context->Post([]() {});
			++Posted;
		}
	});
	for (int32 Round = 0; Round < 200; ++Round)
	{
		ShutdownGameThreadExecutionContext();
		RestartGameThreadExecutionContext();
		FTSBackgroundableTicker::GetCoreTicker().Tick(0.0f);
	}
	bStop.store(true);
	Worker.Wait();
	CHECK(Posted.load() > 0);

	// One delegate advances the context clock by 0.3 s per 0.3 s tick; a duplicate would advance it twice as fast and
	// fire this 0.5 s timer at the first tick. (The real deadline is far away: these ticks take no wall time.)
	int32 Fired = 0;
	TickBoundary();
	Context->AddTimer(0.5, [&Fired]() { ++Fired; });
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.3f);
	CHECK(Fired == 0);
	FTSBackgroundableTicker::GetCoreTicker().Tick(0.3f);
	CHECK(Fired == 1);
}
