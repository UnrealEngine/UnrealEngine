// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/InputThread.h"

#include "GenericPlatform/AsyncInputConsumer.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "HAL/IConsoleManager.h"
#include "HAL/InputThreadPollPolicy.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IInputDevice.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "Templates/SharedPointer.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

// Coverage for FInputThread's poll pause (Add/RemovePollPauseRequest), the frame-rate pause and hitch watchdog built on
// it, and how the input pump reacts. The pause may already be held when these run (a world with the physics-thread
// input route live holds one), so each test works relative to the state it starts in and restores it. The tests that
// observe polling need the input thread running; in a headless or unattended process launch with -AllowHeadlessInputThread.

namespace UE::InputThreadPollPauseTest::Private
{
	// The tests' input is a zero analog sample, which is harmless wherever else it lands (the game-thread consumer hands it to
	// Slate too), sent from a device id no real device has so the tests can tell it apart.
	static const FInputDeviceId TestInputDevice = FInputDeviceId::CreateFromInternalId(0x7E57);

	// The reason these tests hold their pause requests under.
	static const FName TestPauseReason("InputThreadPollPauseTest");

	// How many times Reason is held, as the debug state reports it.
	static int32 HeldCount(FName Reason)
	{
		for (const FInputThreadPollPauseRequest& Request : FInputThread::GetDebugState().PauseRequests)
		{
			if (Request.Reason == Reason)
			{
				return Request.Count;
			}
		}
		return 0;
	}

	// An input-thread-safe device that counts who polls it and, when armed, sends one test sample on its next poll. It stays
	// registered with the application for the rest of the process, because devices cannot be unregistered, so its state is
	// reset per test.
	class FCountingInputDevice final : public IInputDevice
	{
	public:
		std::atomic<int32> InputThreadPolls { 0 };
		std::atomic<int32> GameThreadPolls { 0 };

		void Reset(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler)
		{
			PendingSamples.store(0);
			SetMessageHandler(InMessageHandler);
			InputThreadPolls.store(0);
			GameThreadPolls.store(0);
		}

		void ArmSample()
		{
			PendingSamples.store(1, std::memory_order_release);
		}

		virtual void Tick(float DeltaTime) override
		{
		}

		virtual void SendControllerEvents() override
		{
			if (IsInGameThread())
			{
				GameThreadPolls.fetch_add(1);
			}
			else if (FInputThread::IsInInputThread())
			{
				// Other threads can poll too (the physics step's pre-drain poll); only the input thread's own count here.
				InputThreadPolls.fetch_add(1);
			}

			int32 Expected = 1;
			if (PendingSamples.compare_exchange_strong(Expected, 0, std::memory_order_acq_rel))
			{
				// A poll on another thread can be mid-send while a test's Reset or the proxy swap rebinds the handler.
				TSharedPtr<FGenericApplicationMessageHandler> Handler;
				{
					FScopeLock Lock(&MessageHandlerLock);
					Handler = MessageHandler;
				}
				if (Handler.IsValid())
				{
					Handler->OnControllerAnalog(FGamepadKeyNames::LeftAnalogX, PLATFORMUSERID_NONE, TestInputDevice, 0.0f);
				}
			}
		}

		virtual EInputDeviceThreadAffinity GetThreadAffinity() const override
		{
			return EInputDeviceThreadAffinity::InputThreadSafe;
		}

		virtual void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) override
		{
			FScopeLock Lock(&MessageHandlerLock);
			MessageHandler = InMessageHandler;
		}

		virtual bool Exec(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override
		{
			return false;
		}

		virtual void SetChannelValue(int32 ControllerId, FForceFeedbackChannelType ChannelType, float Value) override
		{
		}

		virtual void SetChannelValues(int32 ControllerId, const FForceFeedbackValues& Values) override
		{
		}

		virtual bool SupportsForceFeedback(int32 ControllerId) override
		{
			return false;
		}

	private:
		std::atomic<int32> PendingSamples { 0 };
		FCriticalSection MessageHandlerLock;
		TSharedPtr<FGenericApplicationMessageHandler> MessageHandler;
	};

	// Counts the test samples that reach it. Drained on the game thread by the tests.
	class FCountingConsumer final : public FAsyncInputConsumer
	{
	public:
		int32 TestSamples = 0;

		virtual void OnControllerAnalog(uint64 EventTimestamp, const FInputEventControllerAnalog& Event) override
		{
			if (Event.InputDevice == TestInputDevice)
			{
				++TestSamples;
			}
		}
	};

	// Registers the counting device with the current platform application once; null when there is no application.
	// The device sends through the application's current message handler, the thread-safe proxy while the thread runs.
	static TSharedPtr<FCountingInputDevice> GetCountingDevice()
	{
		static TSharedPtr<FCountingInputDevice> Device;
		static TWeakPtr<GenericApplication> RegisteredWith;

		const TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
		if (!App.IsValid())
		{
			return nullptr;
		}
		if (!Device.IsValid() || RegisteredWith.Pin() != App)
		{
			Device = MakeShared<FCountingInputDevice>();
			RegisteredWith = App;
			App->AddExternalInputDevice(Device);
		}
		Device->Reset(App->GetMessageHandler());
		return Device;
	}

	// Sleeps the game thread until Predicate holds or TimeoutSeconds pass. Returns whether it held.
	template <typename PredicateType>
	static bool WaitFor(PredicateType&& Predicate, double TimeoutSeconds)
	{
		const double EndSeconds = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Predicate())
		{
			if (FPlatformTime::Seconds() > EndSeconds)
			{
				return false;
			}
			FPlatformProcess::Sleep(0.005f);
		}
		return true;
	}

	// Polls on the game thread every couple of milliseconds for DurationSeconds. Spins between polls, because a sleep
	// can wake on the 15.6ms system timer tick, long enough to count as a game thread stall.
	static void PollOnGameThreadFor(double DurationSeconds)
	{
		const double EndSeconds = FPlatformTime::Seconds() + DurationSeconds;
		double NextPollSeconds = 0.0;
		while (FPlatformTime::Seconds() < EndSeconds)
		{
			if (FPlatformTime::Seconds() >= NextPollSeconds)
			{
				FGenericPlatformInputPump::Get().PollAllDevices();
				NextPollSeconds = FPlatformTime::Seconds() + 0.002;
			}
			FPlatformProcess::Yield();
		}
	}

	// Sets a console variable for the scope, restoring the previous value after.
	struct FScopedConsoleVariable
	{
		FScopedConsoleVariable(const TCHAR* Name, const TCHAR* Value)
			: CVar(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (CVar)
			{
				PreviousValue = CVar->GetString();
				CVar->Set(Value, ECVF_SetByCode);
			}
		}

		~FScopedConsoleVariable()
		{
			if (CVar)
			{
				CVar->Set(*PreviousValue, ECVF_SetByCode);
			}
		}

		IConsoleVariable* CVar = nullptr;
		FString PreviousValue;
	};

	// Turns the frame-rate pause off for the scope: a test process ticking fast would otherwise hold a pause of its own.
	// Members are set before the constructor body runs, so its poll already sees the threshold off and drops a
	// frame-rate pause held from before.
	struct FScopedNoFrameRatePause
	{
		FScopedNoFrameRatePause()
		{
			FGenericPlatformInputPump::Get().PollAllDevices();
		}

		FScopedConsoleVariable Threshold { TEXT("input.Thread.PauseAtGameThreadHz"), TEXT("0") };
	};

	// Skips a test (returning true from RunTest) when it needs the running input thread and a device to watch.
	#define INPUT_THREAD_TEST_REQUIRE_DEVICE(DeviceVariable) \
		if (!FInputThread::IsRunning()) \
		{ \
			AddInfo(TEXT("Skipped: the input thread is not running (launch with -AllowHeadlessInputThread when headless).")); \
			return true; \
		} \
		const TSharedPtr<FCountingInputDevice> DeviceVariable = GetCountingDevice(); \
		if (!DeviceVariable.IsValid()) \
		{ \
			AddInfo(TEXT("Skipped: no platform application to register a device with.")); \
			return true; \
		}
}

using namespace UE::InputThreadPollPauseTest::Private;

// Requests nest: the thread stays paused until the last of several overlapping requests is removed, and removing
// it returns to the state before the test.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadPollPauseRefCountTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.RefCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadPollPauseRefCountTest::RunTest(const FString& /*Parameters*/)
{
	const bool bPausedBefore = FInputThread::IsPollingPaused();
	TestEqual(TEXT("The test's reason is not held before it starts"), HeldCount(TestPauseReason), 0);

	FInputThread::AddPollPauseRequest(TestPauseReason);
	TestTrue(TEXT("Paused while one request is held"), FInputThread::IsPollingPaused());
	TestEqual(TEXT("The debug state names the reason"), HeldCount(TestPauseReason), 1);

	FInputThread::AddPollPauseRequest(TestPauseReason);
	TestEqual(TEXT("The same reason held twice is counted"), HeldCount(TestPauseReason), 2);
	FInputThread::RemovePollPauseRequest(TestPauseReason);
	TestTrue(TEXT("Still paused after removing one of two requests"), FInputThread::IsPollingPaused());
	TestEqual(TEXT("One of the two is left"), HeldCount(TestPauseReason), 1);

	FInputThread::RemovePollPauseRequest(TestPauseReason);
	TestEqual(TEXT("Removing the last request restores the starting state"), FInputThread::IsPollingPaused(), bPausedBefore);
	TestEqual(TEXT("The reason is gone from the debug state"), HeldCount(TestPauseReason), 0);
	return true;
}

// While paused, with the hitch watchdog off, the input thread does not poll even with the game thread stalled, and it
// polls again once the last request is removed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadPollPauseStopsThreadPollsTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.StopsThreadPolls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadPollPauseStopsThreadPollsTest::RunTest(const FString& /*Parameters*/)
{
	INPUT_THREAD_TEST_REQUIRE_DEVICE(Device);
	FScopedNoFrameRatePause NoFrameRatePause;
	FScopedConsoleVariable WatchdogOff(TEXT("input.Thread.HitchWatchdog"), TEXT("0"));

	TestFalse(TEXT("The game thread is not the input thread"), FInputThread::IsInInputThread());

	const bool bPausedBefore = FInputThread::IsPollingPaused();
	if (!bPausedBefore)
	{
		TestTrue(TEXT("The running input thread polls the device"),
			WaitFor([&Device]() { return Device->InputThreadPolls.load() > 0; }, 1.0));
	}

	FInputThread::AddPollPauseRequest(TestPauseReason);

	// A pass already under way when the request lands may still finish, so let the thread settle first.
	FPlatformProcess::Sleep(0.05f);
	Device->InputThreadPolls.store(0);
	FPlatformProcess::Sleep(0.25f);
	TestEqual(TEXT("No input thread polls while paused with the watchdog off"), Device->InputThreadPolls.load(), 0);

	FInputThread::RemovePollPauseRequest(TestPauseReason);

	if (!bPausedBefore)
	{
		TestTrue(TEXT("The input thread polls again once the last request is removed"),
			WaitFor([&Device]() { return Device->InputThreadPolls.load() > 0; }, 1.0));
	}
	else
	{
		AddInfo(TEXT("Resume not checked: another request was already holding the pause."));
	}
	return true;
}

// The game thread's top-up poll covers input-thread-safe devices only when input.Thread.GameThreadTopUpPoll is on,
// except while the input thread's polling is paused: the game thread is then the regular poller and always polls them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadPollPauseForcesTopUpTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.ForcesGameThreadTopUp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadPollPauseForcesTopUpTest::RunTest(const FString& /*Parameters*/)
{
	INPUT_THREAD_TEST_REQUIRE_DEVICE(Device);
	FScopedNoFrameRatePause NoFrameRatePause;
	FScopedConsoleVariable TopUpOff(TEXT("input.Thread.GameThreadTopUpPoll"), TEXT("0"));

	if (!FInputThread::IsPollingPaused())
	{
		Device->GameThreadPolls.store(0);
		FGenericPlatformInputPump::Get().PollAllDevices();
		TestEqual(TEXT("With the top-up off and no pause, the game thread leaves the device to the input thread"), Device->GameThreadPolls.load(), 0);
	}

	FInputThread::AddPollPauseRequest(TestPauseReason);

	// The top-up only tries the pass lock, so a pass in flight on another thread can make one attempt skip.
	const bool bPolled = WaitFor([&Device]()
	{
		FGenericPlatformInputPump::Get().PollAllDevices();
		return Device->GameThreadPolls.load() > 0;
	}, 1.0);
	TestTrue(TEXT("While paused, the game thread polls the device even with the top-up off"), bPolled);

	FInputThread::RemovePollPauseRequest(TestPauseReason);
	return true;
}

// The hitch watchdog: while paused, the input thread polls in place of a game thread that stops polling, and stays
// idle while the game thread keeps polling.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadPollPauseHitchWatchdogTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.HitchWatchdog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadPollPauseHitchWatchdogTest::RunTest(const FString& /*Parameters*/)
{
	INPUT_THREAD_TEST_REQUIRE_DEVICE(Device);
	FScopedNoFrameRatePause NoFrameRatePause;
	FScopedConsoleVariable WatchdogOn(TEXT("input.Thread.HitchWatchdog"), TEXT("1"));

	FInputThread::AddPollPauseRequest(TestPauseReason);

	PollOnGameThreadFor(0.05);
	Device->InputThreadPolls.store(0);
	PollOnGameThreadFor(0.25);
	TestEqual(TEXT("No input thread polls while the game thread keeps polling"), Device->InputThreadPolls.load(), 0);

	// Sleeping here stalls the game thread's polls for far longer than the watchdog's longest allowance.
	Device->InputThreadPolls.store(0);
	FPlatformProcess::Sleep(0.25f);
	const int32 StalledPolls = Device->InputThreadPolls.load();
	TestTrue(TEXT("The input thread polls while the game thread is stalled"), StalledPolls > 0);
	AddInfo(FString::Printf(TEXT("Input thread polls during a 250ms game thread stall: %d"), StalledPolls));

	FInputThread::RemovePollPauseRequest(TestPauseReason);
	return true;
}

// Async consumers keep receiving device input while the thread's polling is paused, both from the game thread's polls
// and from the watchdog's polls during a game thread stall.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadPollPauseAsyncConsumerTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.AsyncConsumerReceivesInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadPollPauseAsyncConsumerTest::RunTest(const FString& /*Parameters*/)
{
	INPUT_THREAD_TEST_REQUIRE_DEVICE(Device);
	FScopedNoFrameRatePause NoFrameRatePause;

	const TSharedRef<FCountingConsumer> Consumer = MakeShared<FCountingConsumer>();
	FGenericPlatformInputPump::Get().RegisterConsumer(Consumer, EInputEventChannel::Game);
	FInputThread::AddPollPauseRequest(TestPauseReason);

	{
		FScopedConsoleVariable WatchdogOff(TEXT("input.Thread.HitchWatchdog"), TEXT("0"));
		Device->ArmSample();
		const bool bReceived = WaitFor([&Consumer]()
		{
			FGenericPlatformInputPump::Get().PollAllDevices();
			Consumer->ProcessQueuedEvents();
			return Consumer->TestSamples > 0;
		}, 1.0);
		TestTrue(TEXT("Input polled by the game thread while paused reaches the consumer"), bReceived);
	}

	{
		FScopedConsoleVariable WatchdogOn(TEXT("input.Thread.HitchWatchdog"), TEXT("1"));
		Consumer->ProcessQueuedEvents();
		Consumer->TestSamples = 0;
		Device->InputThreadPolls.store(0);
		Device->ArmSample();
		// The game thread stalls in this sleep, so only the watchdog's polls can pick the sample up.
		FPlatformProcess::Sleep(0.25f);
		const bool bInputThreadPolled = Device->InputThreadPolls.load() > 0;
		Consumer->ProcessQueuedEvents();
		TestTrue(TEXT("The watchdog polled during the stall"), bInputThreadPolled);
		TestEqual(TEXT("Input polled by the watchdog during a stall reaches the consumer"), Consumer->TestSamples, 1);
	}

	FInputThread::RemovePollPauseRequest(TestPauseReason);
	FGenericPlatformInputPump::Get().UnregisterConsumer(Consumer);
	return true;
}

// The frame-rate pause policy: wants the pause once a window's median frame rate reaches the threshold, ignores hitches,
// resumes only below the hysteresis band, and never pauses with the threshold off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadFrameRatePollPausePolicyTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.FrameRatePolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadFrameRatePollPausePolicyTest::RunTest(const FString& /*Parameters*/)
{
	using UE::InputThread::Private::FFrameRatePollPausePolicy;
	constexpr int32 Window = FFrameRatePollPausePolicy::WindowFrames;
	constexpr double ThresholdHz = 119.0;

	const auto FeedWindow = [](FFrameRatePollPausePolicy& Policy, double FrameSeconds, double InThresholdHz)
	{
		for (int32 Index = 0; Index < Window; ++Index)
		{
			Policy.AddFrame(FrameSeconds, InThresholdHz);
		}
	};

	{
		FFrameRatePollPausePolicy Policy;
		for (int32 Index = 0; Index < Window - 1; ++Index)
		{
			Policy.AddFrame(1.0 / 120.0, ThresholdHz);
		}
		TestFalse(TEXT("No decision before the first window fills"), Policy.WantsPause());
		Policy.AddFrame(1.0 / 120.0, ThresholdHz);
		TestTrue(TEXT("120 Hz pauses at a 119 Hz threshold"), Policy.WantsPause());
		TestEqual(TEXT("Median frame time is measured"), Policy.GetMedianFrameSeconds(), 1.0 / 120.0, 1e-9);
	}

	{
		FFrameRatePollPausePolicy Policy;
		FeedWindow(Policy, 1.0 / 60.0, ThresholdHz);
		TestFalse(TEXT("60 Hz does not pause"), Policy.WantsPause());
		FeedWindow(Policy, 1.0 / 118.0, ThresholdHz);
		TestFalse(TEXT("118 Hz does not pause"), Policy.WantsPause());
		FeedWindow(Policy, 1.0 / 300.0, ThresholdHz);
		TestTrue(TEXT("Uncapped 300 Hz pauses"), Policy.WantsPause());
	}

	{
		FFrameRatePollPausePolicy Policy;
		FeedWindow(Policy, 1.0 / 120.0, ThresholdHz);
		for (int32 Index = 0; Index < Window - 2; ++Index)
		{
			Policy.AddFrame(1.0 / 120.0, ThresholdHz);
		}
		Policy.AddFrame(0.25, ThresholdHz);
		Policy.AddFrame(0.1, ThresholdHz);
		TestTrue(TEXT("Hitches inside a window do not resume"), Policy.WantsPause());

		FeedWindow(Policy, 1.0 / 110.0, ThresholdHz);
		TestTrue(TEXT("110 Hz stays paused, inside the hysteresis band"), Policy.WantsPause());
		FeedWindow(Policy, 1.0 / 100.0, ThresholdHz);
		TestFalse(TEXT("100 Hz resumes, below 90% of the threshold"), Policy.WantsPause());
		FeedWindow(Policy, 1.0 / 115.0, ThresholdHz);
		TestFalse(TEXT("115 Hz does not pause again"), Policy.WantsPause());
	}

	{
		FFrameRatePollPausePolicy Policy;
		FeedWindow(Policy, 1.0 / 240.0, ThresholdHz);
		TestTrue(TEXT("Paused before the threshold is turned off"), Policy.WantsPause());
		Policy.AddFrame(1.0 / 240.0, 0.0);
		TestFalse(TEXT("A threshold of 0 drops the pause at once"), Policy.WantsPause());
		FeedWindow(Policy, 1.0 / 240.0, 0.0);
		TestFalse(TEXT("A threshold of 0 never pauses"), Policy.WantsPause());
		TestEqual(TEXT("The median is still measured with the threshold off"), Policy.GetMedianFrameSeconds(), 1.0 / 240.0, 1e-9);
	}
	return true;
}

// How long the watchdog lets the game thread go without polling: twice its frame time, within two input ticks and 50ms.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadGameThreadStallSecondsTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.GameThreadStallSeconds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadGameThreadStallSecondsTest::RunTest(const FString& /*Parameters*/)
{
	using UE::InputThread::Private::GetGameThreadStallSeconds;
	using UE::InputThread::Private::MaxGameThreadStallSeconds;
	constexpr double InputTick = 1.0 / 120.0;

	TestEqual(TEXT("No frame time measured yet: two input ticks"), GetGameThreadStallSeconds(0.0, InputTick), 2.0 * InputTick, 1e-9);
	TestEqual(TEXT("A 240 Hz game thread still gets two input ticks"), GetGameThreadStallSeconds(1.0 / 240.0, InputTick), 2.0 * InputTick, 1e-9);
	TestEqual(TEXT("A 60 Hz game thread gets two frames"), GetGameThreadStallSeconds(1.0 / 60.0, InputTick), 2.0 / 60.0, 1e-9);
	TestEqual(TEXT("A 30 Hz game thread is capped"), GetGameThreadStallSeconds(1.0 / 30.0, InputTick), MaxGameThreadStallSeconds, 1e-9);
	return true;
}

// The frame-rate pause threshold follows input.Thread.Hz, the one source of truth for the thread's rate, unless
// input.Thread.PauseAtGameThreadHz sets it explicitly or turns it off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadPauseThresholdFromTickHzTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.ThresholdFromTickHz",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadPauseThresholdFromTickHzTest::RunTest(const FString& /*Parameters*/)
{
	{
		FScopedConsoleVariable Threshold(TEXT("input.Thread.PauseAtGameThreadHz"), TEXT("-1"));
		FScopedConsoleVariable Hz(TEXT("input.Thread.Hz"), TEXT("120"));
		const FInputThreadDebugState State = FInputThread::GetDebugState();
		TestEqual(TEXT("By default the threshold is one less than input.Thread.Hz"), State.PauseAtGameThreadHz, 119);
		TestTrue(TEXT("Reported as derived from the tick rate"), State.bPauseThresholdFromTickHz);
		TestEqual(TEXT("Resumes below 90% of the threshold"), State.ResumeBelowGameThreadHz, 107);
	}
	{
		FScopedConsoleVariable Threshold(TEXT("input.Thread.PauseAtGameThreadHz"), TEXT("-1"));
		FScopedConsoleVariable Hz(TEXT("input.Thread.Hz"), TEXT("250"));
		TestEqual(TEXT("The threshold moves with input.Thread.Hz"), FInputThread::GetDebugState().PauseAtGameThreadHz, 249);
	}
	{
		FScopedConsoleVariable Threshold(TEXT("input.Thread.PauseAtGameThreadHz"), TEXT("200"));
		const FInputThreadDebugState State = FInputThread::GetDebugState();
		TestEqual(TEXT("An explicit threshold wins"), State.PauseAtGameThreadHz, 200);
		TestFalse(TEXT("Reported as explicit"), State.bPauseThresholdFromTickHz);
	}
	{
		FScopedConsoleVariable Threshold(TEXT("input.Thread.PauseAtGameThreadHz"), TEXT("0"));
		TestEqual(TEXT("0 turns the frame-rate pause off"), FInputThread::GetDebugState().PauseAtGameThreadHz, 0);
	}
	return true;
}

// input.Thread.ForcePollState overrides the requests either way, while the requests themselves stay tracked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadForcePollStateTest,
	"System.Runtime.ApplicationCore.InputThread.PollPause.ForcePollState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadForcePollStateTest::RunTest(const FString& /*Parameters*/)
{
	const bool bPausedBefore = FInputThread::IsPollingPaused();

	FInputThread::AddPollPauseRequest(TestPauseReason);
	{
		FScopedConsoleVariable Force(TEXT("input.Thread.ForcePollState"), TEXT("1"));
		TestFalse(TEXT("Forced polling ignores a held request"), FInputThread::IsPollingPaused());
		const FInputThreadDebugState State = FInputThread::GetDebugState();
		TestTrue(TEXT("The forced state is reported"), State.ForcedPollState == EInputThreadForcedPollState::Polling);
		TestFalse(TEXT("The effective state is reported"), State.bPollingPaused);
		TestEqual(TEXT("The overridden request is still listed"), HeldCount(TestPauseReason), 1);
	}
	TestTrue(TEXT("The requests decide again once the override is cleared"), FInputThread::IsPollingPaused());
	FInputThread::RemovePollPauseRequest(TestPauseReason);

	{
		FScopedConsoleVariable Force(TEXT("input.Thread.ForcePollState"), TEXT("0"));
		TestTrue(TEXT("Forced pause pauses with no request of ours held"), FInputThread::IsPollingPaused());
		TestTrue(TEXT("The forced state is reported"), FInputThread::GetDebugState().ForcedPollState == EInputThreadForcedPollState::Paused);
	}
	TestEqual(TEXT("Clearing the override restores the starting state"), FInputThread::IsPollingPaused(), bPausedBefore);
	TestTrue(TEXT("No override is reported"), FInputThread::GetDebugState().ForcedPollState == EInputThreadForcedPollState::None);
	return true;
}

#undef INPUT_THREAD_TEST_REQUIRE_DEVICE

#endif // WITH_DEV_AUTOMATION_TESTS
