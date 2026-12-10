// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#include "Async/ManualResetEvent.h"
#include "EventLoop/EventLoopIOManagerNull.h"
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

#if PLATFORM_HAS_BSD_SOCKETS && PLATFORM_HAS_BSD_SOCKET_FEATURE_SELECT
#include "EventLoop/BSDSocket/EventLoopIOManagerBSDSocketSelect.h"
#endif

namespace UE::EventLoop
{
	namespace
	{
		// Waits every backend must honor and the time a return may take; the bounds and the blocking wait are
		// scaled where they are used.
		namespace ContractTestBounds
		{
			const FTimespan IdleWait = FTimespan::FromMilliseconds(50);
			const FTimespan IdleWaitTolerance = FTimespan::FromMilliseconds(5);
			const FTimespan BlockingWait = FTimespan::FromSeconds(2);
			// Real time the notifier sleeps inside a poll before it notifies; unscaled.
			const FTimespan NotifyDelay = FTimespan::FromMilliseconds(100);
			const FTimespan PreemptBound = FTimespan::FromMilliseconds(100);
			const FTimespan WakeBound = FTimespan::FromMilliseconds(250);
			const FMonotonicTimeSpan HandshakeTimeout = FMonotonicTimeSpan::FromSeconds(5.0);
		}

		FTimespan ContractTestElapsedSince(double StartSeconds)
		{
			return FTimespan::FromSeconds(FPlatformTime::Seconds() - StartSeconds);
		}
	}

	// The IIOManager contract every backend meets: Poll honors its wait, and a Notify issued before or during a
	// Poll ends it promptly. Init runs before the sections and Shutdown after them. Instantiated per backend below.
	template <typename IOManagerType>
	void RunIOManagerContractSections()
	{
		FMockEventLoop EventLoop;
		IOManagerType IOManager(EventLoop, typename IOManagerType::FParams());
		REQUIRE(IOManager.Init());

		SECTION("Idle poll honors a short wait")
		{
			const double StartTime = FPlatformTime::Seconds();
			IOManager.Poll(ContractTestBounds::IdleWait);
			const FTimespan Elapsed = ContractTestElapsedSince(StartTime);
			INFO("elapsed ms: " << Elapsed.GetTotalMilliseconds());
			CHECK(Elapsed >= ContractTestBounds::IdleWait - ContractTestBounds::IdleWaitTolerance);
			CHECK(Elapsed < ContractTestBounds::IdleWait + ScaleEventLoopTestBound(ContractTestBounds::WakeBound));
		}

		SECTION("Notify before poll returns without waiting")
		{
			IOManager.Notify();
			const double StartTime = FPlatformTime::Seconds();
			IOManager.Poll(ScaleEventLoopTestBound(ContractTestBounds::BlockingWait));
			const FTimespan Elapsed = ContractTestElapsedSince(StartTime);
			INFO("elapsed ms: " << Elapsed.GetTotalMilliseconds());
			CHECK(Elapsed < ScaleEventLoopTestBound(ContractTestBounds::PreemptBound));
		}

		SECTION("Notify issued during a poll ends it within the wake bound")
		{
			if (FPlatformProcess::SupportsMultithreading())
			{
				UE::FManualResetEvent PollStarted;
				std::atomic<bool> bNotifierTimedOut = false;
				FThread Notifier(TEXT("EventLoopContractNotifier"), [&IOManager, &PollStarted, &bNotifierTimedOut]()
				{
					if (!PollStarted.WaitFor(ScaleEventLoopTestTimeout(ContractTestBounds::HandshakeTimeout)))
					{
						bNotifierTimedOut = true;
						return;
					}
					FPlatformProcess::Sleep(static_cast<float>(ContractTestBounds::NotifyDelay.GetTotalSeconds()));
					IOManager.Notify();
				});

				// Releases and joins the notifier on every exit path.
				ON_SCOPE_EXIT
				{
					if (Notifier.IsJoinable())
					{
						PollStarted.Notify();
						Notifier.Join();
					}
				};

				const double StartTime = FPlatformTime::Seconds();
				PollStarted.Notify();
				IOManager.Poll(ScaleEventLoopTestBound(ContractTestBounds::BlockingWait));
				const FTimespan Elapsed = ContractTestElapsedSince(StartTime);
				Notifier.Join();

				const FTimespan WakeCeiling =
					ContractTestBounds::NotifyDelay + ScaleEventLoopTestBound(ContractTestBounds::WakeBound);
				INFO("elapsed ms: " << Elapsed.GetTotalMilliseconds());
				CHECK(!bNotifierTimedOut);
				CHECK(Elapsed >= ContractTestBounds::NotifyDelay - ContractTestBounds::IdleWaitTolerance);
				CHECK(Elapsed < WakeCeiling);
			}
		}

		IOManager.Shutdown();
	}

	TEST_CASE("EventLoop::IOManagerContract::Null", "[Online][EventLoop][IOManager][Threading][Smoke]")
	{
		RunIOManagerContractSections<FIOManagerNull>();
	}

#if PLATFORM_HAS_BSD_SOCKETS && PLATFORM_HAS_BSD_SOCKET_FEATURE_SELECT
	TEST_CASE("EventLoop::IOManagerContract::BSDSocketSelect", "[Online][EventLoop][IOManager][Threading][Smoke]")
	{
		RunIOManagerContractSections<FIOManagerBSDSocketSelect>();
	}
#endif
} // UE::EventLoop
