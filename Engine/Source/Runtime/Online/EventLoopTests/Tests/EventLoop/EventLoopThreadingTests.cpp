// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#include "Async/ManualResetEvent.h"
#include "EventLoop/EventLoop.h"
#include "EventLoop/EventLoopIOManagerNull.h"
#include "EventLoopTestCommon.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Thread.h"
#include "Misc/MonotonicTime.h"
#include "Misc/ScopeExit.h"
#include "Misc/Timespan.h"
#include "TestHarness.h"

#include <atomic>

namespace UE::EventLoop
{
	namespace
	{
		namespace ThreadingTestConfig
		{
			constexpr int32 NumProducers = 4;
			constexpr int32 TasksPerProducer = 200;
			// Even, so that every second timer is cleared right after it is set.
			constexpr int32 TimersPerProducer = 50;
			const FTimespan IterationWait = FTimespan::FromSeconds(1);
			const FMonotonicTimeSpan JoinTimeout = FMonotonicTimeSpan::FromSeconds(10.0);
			const FTimespan ShutdownWakeBound = FTimespan::FromMilliseconds(500);
		}

		// Written on the loop thread by the tasks and callbacks the producers queue; read by the test thread
		// after every join.
		struct FThreadingTestCounters
		{
			std::atomic<int32> TasksRun = 0;
			std::atomic<int32> TimersFired = 0;
			std::atomic<int32> TimersCleared = 0;
		};
	}

	TEST_CASE("EventLoop::Threading::ProducersAgainstLoopThread", "[Online][EventLoop][Threading][Smoke]")
	{
		if (!FPlatformProcess::SupportsMultithreading())
		{
			return;
		}

		// Everything the threads touch is declared before the threads, so it outlives them on every exit path.
		TEventLoop<FIOManagerNull> EventLoop;
		FThreadingTestCounters Counters;
		UE::FManualResetEvent LoopReady;
		UE::FManualResetEvent LoopExited;
		UE::FManualResetEvent BarrierFired;
		std::atomic<bool> bInitSucceeded = false;
		std::atomic<bool> bShutdownCallbackRan = false;
		const FMonotonicTimeSpan JoinTimeout = ScaleEventLoopTestTimeout(ThreadingTestConfig::JoinTimeout);

		// The loop thread owns Init and the iterations. The per-iteration wait bounds the thread's lifetime even
		// if a wake were lost.
		FThread LoopThread(TEXT("EventLoopThreadingTestLoop"), [&EventLoop, &LoopReady, &LoopExited, &bInitSucceeded]()
		{
			bInitSucceeded = EventLoop.Init();
			LoopReady.Notify();
			while (EventLoop.RunOnce(ThreadingTestConfig::IterationWait))
			{
			}
			LoopExited.Notify();
		});

		// Joins the loop thread on every exit path; a second shutdown request after completion is harmless.
		ON_SCOPE_EXIT
		{
			EventLoop.RequestShutdown();
			if (LoopThread.IsJoinable())
			{
				LoopThread.Join();
			}
		};

		// Producers start at once, so calls may land before Init has finished. Each producer only posts, so
		// its join is finite on every exit path.
		FThread Producers[ThreadingTestConfig::NumProducers];
		ON_SCOPE_EXIT
		{
			for (FThread& Producer : Producers)
			{
				if (Producer.IsJoinable())
				{
					Producer.Join();
				}
			}
		};
		for (int32 ProducerIndex = 0; ProducerIndex < ThreadingTestConfig::NumProducers; ++ProducerIndex)
		{
			Producers[ProducerIndex] = FThread(TEXT("EventLoopThreadingTestProducer"), [&EventLoop, &Counters]()
			{
				for (int32 Index = 0; Index < ThreadingTestConfig::TasksPerProducer; ++Index)
				{
					EventLoop.PostAsyncTask([&Counters]() { ++Counters.TasksRun; });
				}
				for (int32 Index = 0; Index < ThreadingTestConfig::TimersPerProducer; ++Index)
				{
					FTimerHandle Handle = EventLoop.SetTimer([&Counters]() { ++Counters.TimersFired; },
						FTimespan::Zero());
					if (Index % 2 == 1)
					{
						EventLoop.ClearTimer(Handle, [&Counters]() { ++Counters.TimersCleared; });
					}
				}
			});
		}

		for (FThread& Producer : Producers)
		{
			Producer.Join();
		}

		CHECK_MESSAGE("loop thread did not finish Init", LoopReady.WaitFor(JoinTimeout));
		CHECK(bInitSucceeded.load());

		// A zero-rate timer set after the producers finished fires in a tick that has already applied every
		// request queued before it; the counts below are final once the loop thread has exited.
		EventLoop.SetTimer([&BarrierFired]() { BarrierFired.Notify(); }, FTimespan::Zero());
		CHECK_MESSAGE("barrier timer did not fire", BarrierFired.WaitFor(JoinTimeout));

		const double ShutdownRequestTime = FPlatformTime::Seconds();
		EventLoop.RequestShutdown([&bShutdownCallbackRan]() { bShutdownCallbackRan = true; });
		CHECK_MESSAGE("loop thread did not exit after RequestShutdown", LoopExited.WaitFor(JoinTimeout));
		const FTimespan ShutdownLatency = FTimespan::FromSeconds(FPlatformTime::Seconds() - ShutdownRequestTime);
		LoopThread.Join();

		const int32 TotalTimers = ThreadingTestConfig::NumProducers * ThreadingTestConfig::TimersPerProducer;
		const int32 TimersKept = TotalTimers / 2;
		const int32 TimersClearedRequested = TotalTimers - TimersKept;
		CHECK(bShutdownCallbackRan.load());
		CHECK(Counters.TasksRun.load() == ThreadingTestConfig::NumProducers * ThreadingTestConfig::TasksPerProducer);
		CHECK(Counters.TimersCleared.load() == TimersClearedRequested);
		// A cleared timer fires once if a tick ran between its set and its clear, otherwise never.
		CHECK(Counters.TimersFired.load() >= TimersKept);
		CHECK(Counters.TimersFired.load() <= TimersKept + TimersClearedRequested);
		INFO("shutdown latency ms: " << ShutdownLatency.GetTotalMilliseconds());
		CHECK(ShutdownLatency < ScaleEventLoopTestBound(ThreadingTestConfig::ShutdownWakeBound));
	}
} // UE::EventLoop
