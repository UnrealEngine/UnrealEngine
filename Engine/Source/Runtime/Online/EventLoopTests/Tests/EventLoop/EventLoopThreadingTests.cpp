// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#include "Async/ManualResetEvent.h"
#include "EventLoop/EventLoop.h"
#include "EventLoop/EventLoopIOManagerNull.h"
#include "EventLoop/EventLoopSignal.h"
#include "EventLoop/IEventLoopIOManager.h"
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

		namespace SignalStressConfig
		{
			constexpr int32 NumProducers = 4;
			constexpr int32 PostsPerProducer = 200;
		}

		// The null backend plus a count of the wakes it was asked for, read after every thread has joined.
		class FCountingNullIOManager final : public IIOManager
		{
		public:
			using FIOAccess = FIOAccessNull;

			struct FParams
			{
			};

			FCountingNullIOManager(IEventLoop&, FParams&&)
			{
			}

			virtual bool Init() override
			{
				return true;
			}

			virtual void Shutdown() override
			{
			}

			virtual void Notify() override
			{
				++NotifyCount;
				Event.Notify();
			}

			virtual void Poll(FTimespan WaitTime) override
			{
				Event.WaitFor(FMonotonicTimeSpan::FromSeconds(WaitTime.GetTotalSeconds()));
				Event.Reset();
			}

			FIOAccess& GetIOAccess()
			{
				return IOAccess;
			}

			static std::atomic<int32> NotifyCount;

		private:
			FIOAccess IOAccess;
			UE::FManualResetEvent Event;
		};

		std::atomic<int32> FCountingNullIOManager::NotifyCount{0};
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
		const double BarrierSetTime = FPlatformTime::Seconds();
		EventLoop.SetTimer([&BarrierFired]() { BarrierFired.Notify(); }, FTimespan::Zero());
		CHECK_MESSAGE("barrier timer did not fire", BarrierFired.WaitFor(JoinTimeout));
		const FTimespan BarrierLatency = FTimespan::FromSeconds(FPlatformTime::Seconds() - BarrierSetTime);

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
		INFO("barrier latency ms: " << BarrierLatency.GetTotalMilliseconds()
			<< ", shutdown latency ms: " << ShutdownLatency.GetTotalMilliseconds());
		// Bounded so a lost wake fails the case rather than costing the iteration wait.
		CHECK(BarrierLatency < ScaleEventLoopTestBound(ThreadingTestConfig::ShutdownWakeBound));
		CHECK(ShutdownLatency < ScaleEventLoopTestBound(ThreadingTestConfig::ShutdownWakeBound));
	}

	TEST_CASE("EventLoop::Threading::SignalsAndPostsAgainstLoopThread", "[Online][EventLoop][Threading][Smoke]")
	{
		if (!FPlatformProcess::SupportsMultithreading())
		{
			return;
		}

		FCountingNullIOManager::NotifyCount = 0;

		// Everything the threads touch is declared before the threads. The signal precedes the loop, which detaches it
		// when destroyed first.
		FEventLoopSignal Signal;
		TEventLoop<FCountingNullIOManager> EventLoop;
		std::atomic<int32> TasksRun = 0;
		std::atomic<int32> SignalCallbacks = 0;
		std::atomic<int32> Iterations = 0;
		UE::FManualResetEvent LoopReady;
		UE::FManualResetEvent RegistrationApplied;
		UE::FManualResetEvent LoopExited;
		UE::FManualResetEvent BarrierFired;
		std::atomic<bool> bInitSucceeded = false;
		std::atomic<bool> bShutdownCallbackRan = false;
		const FMonotonicTimeSpan JoinTimeout = ScaleEventLoopTestTimeout(ThreadingTestConfig::JoinTimeout);

		// Registered before Init, so the loop thread's first drain applies it; the post after it runs in the same
		// drain, once the registration is in place, and releases the producers.
		EventLoop.RegisterSignal(Signal, [&SignalCallbacks]() { ++SignalCallbacks; });
		EventLoop.PostAsyncTask([&RegistrationApplied]() { RegistrationApplied.Notify(); });

		FThread LoopThread(TEXT("EventLoopSignalStressLoop"),
			[&EventLoop, &LoopReady, &LoopExited, &bInitSucceeded, &Iterations]()
		{
			bInitSucceeded = EventLoop.Init();
			LoopReady.Notify();
			bool bContinue = true;
			while (bContinue)
			{
				bContinue = EventLoop.RunOnce(ThreadingTestConfig::IterationWait);
				++Iterations;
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

		CHECK_MESSAGE("loop thread did not finish Init", LoopReady.WaitFor(JoinTimeout));
		CHECK(bInitSucceeded.load());
		REQUIRE_MESSAGE("registration was not applied", RegistrationApplied.WaitFor(JoinTimeout));

		// Each producer posts a task that posts its follow-up from the loop thread, and triggers the signal per post.
		FThread Producers[SignalStressConfig::NumProducers];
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
		for (int32 ProducerIndex = 0; ProducerIndex < SignalStressConfig::NumProducers; ++ProducerIndex)
		{
			Producers[ProducerIndex] = FThread(TEXT("EventLoopSignalStressProducer"), [&EventLoop, &Signal, &TasksRun]()
			{
				for (int32 Index = 0; Index < SignalStressConfig::PostsPerProducer; ++Index)
				{
					EventLoop.PostAsyncTask([&EventLoop, &TasksRun]()
					{
						++TasksRun;
						EventLoop.PostAsyncTask([&TasksRun]() { ++TasksRun; });
					});
					Signal.Trigger();
				}
			});
		}

		for (FThread& Producer : Producers)
		{
			Producer.Join();
		}

		// A zero-rate timer set after the producers finished fires in a tick that follows every post they made, and
		// the follow-ups run in the drains that follow; the counts below are final once the loop thread has exited.
		const double BarrierSetTime = FPlatformTime::Seconds();
		EventLoop.SetTimer([&BarrierFired]() { BarrierFired.Notify(); }, FTimespan::Zero());
		CHECK_MESSAGE("barrier timer did not fire", BarrierFired.WaitFor(JoinTimeout));
		const FTimespan BarrierLatency = FTimespan::FromSeconds(FPlatformTime::Seconds() - BarrierSetTime);

		const double ShutdownRequestTime = FPlatformTime::Seconds();
		EventLoop.RequestShutdown([&bShutdownCallbackRan]() { bShutdownCallbackRan = true; });
		CHECK_MESSAGE("loop thread did not exit after RequestShutdown", LoopExited.WaitFor(JoinTimeout));
		const FTimespan ShutdownLatency = FTimespan::FromSeconds(FPlatformTime::Seconds() - ShutdownRequestTime);
		LoopThread.Join();

		INFO("iterations: " << Iterations.load() << ", signal callbacks: " << SignalCallbacks.load()
			<< ", notifies: " << FCountingNullIOManager::NotifyCount.load()
			<< ", barrier latency ms: " << BarrierLatency.GetTotalMilliseconds()
			<< ", shutdown latency ms: " << ShutdownLatency.GetTotalMilliseconds());
		CHECK(bShutdownCallbackRan.load());
		CHECK(TasksRun.load() == 2 * SignalStressConfig::NumProducers * SignalStressConfig::PostsPerProducer);
		// At most one callback per iteration, and at least one: every trigger landed after the registration applied.
		CHECK(SignalCallbacks.load() >= 1);
		CHECK(SignalCallbacks.load() <= Iterations.load());
		// At most one wake per iteration, plus the deferred wake Init issues for the pre-init posts.
		CHECK(FCountingNullIOManager::NotifyCount.load() <= Iterations.load() + 1);
		CHECK(!Signal.IsRegistered());
		// Bounded so a lost wake fails the case rather than costing the iteration wait.
		CHECK(BarrierLatency < ScaleEventLoopTestBound(ThreadingTestConfig::ShutdownWakeBound));
		CHECK(ShutdownLatency < ScaleEventLoopTestBound(ThreadingTestConfig::ShutdownWakeBound));
	}
} // UE::EventLoop
