// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "VirtualizationLoreConnection.h"
#include "VirtualizationLoreTestFakes.h"

#if UE_VA_WITH_SLATE
#include "Widgets/Notifications/SNotificationList.h"
#endif // UE_VA_WITH_SLATE

#include <atomic>

namespace UE::Virtualization
{

namespace
{

FLoreConnectionSettings MakeTestSettings()
{
	FLoreConnectionSettings Settings;
	Settings.RemoteUrl = TEXT("lores://host");
	Settings.RepositoryName = TEXT("a/b");
	return Settings;
}

/** Runs Fn on its own thread so a Connect that blocks without a limit fails the test instead of hanging it. */
bool RunBounded(TFunction<bool()> Fn, double TimeoutSeconds, bool& bOutResult)
{
	TFuture<bool> Future = Async(EAsyncExecution::Thread, MoveTemp(Fn));
	if (!Future.WaitFor(FTimespan::FromSeconds(TimeoutSeconds)))
	{
		bOutResult = false;
		return false;
	}
	bOutResult = Future.Get();
	return true;
}

/** Jobs run on a real thread, so a fake OpenSession can block while the test drives the fake clock. */
void UseThreadRunner(FLoreConnectionEnvironment& Env)
{
	Env.RunAsync = [](TUniqueFunction<void()> Job)
	{
		Async(EAsyncExecution::Thread, MoveTemp(Job));
	};
}

/** Wraps the env's notification hook to count thread-safely and keep the latest "Log in" action. */
struct FNotificationCapture
{
	std::atomic<int32> Count{ 0 };
	FCriticalSection CS;
	TSharedPtr<TUniqueFunction<void()>> Action;

	void Attach(FLoreConnectionEnvironment& Env)
	{
		Env.ShowLoginNotification = [this](const FText&, TUniqueFunction<void()> OnClicked)
		{
			++Count;
			FScopeLock Lock(&CS);
			Action = MakeShared<TUniqueFunction<void()>>(MoveTemp(OnClicked));
		};
	}

	bool Invoke()
	{
		TSharedPtr<TUniqueFunction<void()>> Local;
		{
			FScopeLock Lock(&CS);
			Local = Action;
		}
		if (!Local.IsValid() || !Local->IsSet())
		{
			return false;
		}
		(*Local)();
		return true;
	}
};

/** One failing Connect per retry interval, so a notification fires on a later attempt too. */
void ConnectRounds(FLoreConnection& Connection, FLoreConnectionTestEnv& Env, int32 Rounds)
{
	for (int32 Round = 0; Round < Rounds; ++Round)
	{
		Connection.Connect();
		Env.Clock += LoreReconnectIntervalSeconds + 1.0;
	}
}

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionConnectedTest, "System.Virtualization.Lore.Connection.Connected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionConnectedTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());

	TestTrue(TEXT("Connect succeeds"), Connection.Connect());
	TestTrue(TEXT("Session is set"), Connection.GetSession().IsValid());
	TestEqual(TEXT("One session opened"), Env.Service.OpenCalls.load(), 1);
	TestEqual(TEXT("The session is opened on the configured remote"), Env.Service.LastRemoteUrl, FString(TEXT("lores://host")));
	TestEqual(TEXT("The session is opened for the configured repository"), Env.Service.LastRepositoryName, FString(TEXT("a/b")));
	TestEqual(TEXT("Probe asked once"), Env.Service.Remote->NumExistsCalls(), 1);
	TestEqual(TEXT("No failure"), Connection.GetLastFailure(), ELoreConnectFailure::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionFailureReasonsTest, "System.Virtualization.Lore.Connection.FailureReasons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionFailureReasonsTest::RunTest(const FString&)
{
	{
		AddExpectedMessagePlain(TEXT("Lore backend unavailable: liblore missing"), ELogVerbosity::Display);
		FLoreConnectionTestEnv Env;
		Env.Service.UnavailableReason = TEXT("liblore missing");
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		TestFalse(TEXT("Lore unavailable: Connect"), Connection.Connect());
		TestEqual(TEXT("Lore unavailable: reason"), Connection.GetLastFailure(), ELoreConnectFailure::Unavailable);
		TestFalse(TEXT("Lore unavailable: no session"), Connection.GetSession().IsValid());
		TestEqual(TEXT("Lore unavailable: no login check"), Env.Service.LoginStateCalls.load(), 0);
		TestEqual(TEXT("Lore unavailable: no session opened"), Env.Service.OpenCalls.load(), 0);
	}
	{
		FLoreConnectionTestEnv Env;
		Env.Service.LoginState = ELoreLoginState::NotLoggedIn;
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		TestFalse(TEXT("Not logged in: Connect"), Connection.Connect());
		TestEqual(TEXT("Not logged in: reason"), Connection.GetLastFailure(), ELoreConnectFailure::NotLoggedIn);
		TestEqual(TEXT("Not logged in: notification not taken away"), Env.NotificationHideCount, 0);

		// A login from a terminal: the next attempt connects and the notification is no longer wanted.
		Env.Service.LoginState = ELoreLoginState::LoggedIn;
		Env.Clock += 2.0;
		TestTrue(TEXT("Logged in later: Connect"), Connection.Connect());
		TestEqual(TEXT("Logged in later: notification taken away"), Env.NotificationHideCount, 1);
	}
	{
		AddExpectedMessagePlain(TEXT("Lore backend unavailable: repository 'a/b' not found on lores://host"), ELogVerbosity::Display);
		FLoreConnectionTestEnv Env;
		Env.Service.OpenError = TEXT("repository 'a/b' not found on lores://host");
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		TestFalse(TEXT("Open failed: Connect"), Connection.Connect());
		TestEqual(TEXT("Open failed: reason"), Connection.GetLastFailure(), ELoreConnectFailure::SessionOpenFailed);
	}
	{
		FLoreConnectionTestEnv Env;
		Env.Service.Remote->SetTransportFailure(true);
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		TestFalse(TEXT("Probe failed: Connect"), Connection.Connect());
		TestEqual(TEXT("Probe failed: reason"), Connection.GetLastFailure(), ELoreConnectFailure::Unreachable);
		TestFalse(TEXT("Probe failed: no session"), Connection.GetSession().IsValid());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionNoNetworkWithoutLoginTest, "System.Virtualization.Lore.Connection.NoNetworkWithoutLogin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionNoNetworkWithoutLoginTest::RunTest(const FString&)
{
	for (const ELoreLoginState State : { ELoreLoginState::NotLoggedIn, ELoreLoginState::Expired })
	{
		FLoreConnectionTestEnv Env;
		Env.Service.LoginState = State;
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		TestFalse(TEXT("Connect fails"), Connection.Connect());
		TestEqual(TEXT("Reason is NotLoggedIn"), Connection.GetLastFailure(), ELoreConnectFailure::NotLoggedIn);
		TestEqual(TEXT("No session opened"), Env.Service.OpenCalls.load(), 0);
		TestEqual(TEXT("No probe"), Env.Service.Remote->NumExistsCalls(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionUnknownLoginProbesTest, "System.Virtualization.Lore.Connection.UnknownLoginProbes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionUnknownLoginProbesTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	Env.Service.LoginState = ELoreLoginState::Unknown;
	FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
	TestTrue(TEXT("Connect proceeds to the probe and succeeds"), Connection.Connect());
	TestEqual(TEXT("A session is opened"), Env.Service.OpenCalls.load(), 1);
	TestEqual(TEXT("Probe asked"), Env.Service.Remote->NumExistsCalls(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionStartRunsInBackgroundTest, "System.Virtualization.Lore.Connection.StartRunsInBackground",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionStartRunsInBackgroundTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	Env.bManualRunner = true;
	FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());

	Connection.Start();
	TestEqual(TEXT("Start queued one job"), Env.JobsStarted, 1);
	TestEqual(TEXT("Start did not run it"), Env.Service.OpenCalls.load(), 0);

	Env.RunPending();
	TestEqual(TEXT("The job ran once"), Env.Service.OpenCalls.load(), 1);

	TestTrue(TEXT("A later Connect is true"), Connection.Connect());
	TestEqual(TEXT("No second job"), Env.JobsStarted, 1);
	TestEqual(TEXT("Still one session opened"), Env.Service.OpenCalls.load(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionBudgetBoundsWaitTest, "System.Virtualization.Lore.Connection.BudgetBoundsWait",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionBudgetBoundsWaitTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	FEvent* Gate = FPlatformProcess::GetSynchEventFromPool(true);
	Env.Service.OpenGate = Gate;
	FLoreConnectionSettings Settings = MakeTestSettings();
	Settings.ConnectWaitSeconds = 0.2;
	FLoreConnectionEnvironment ConnectEnv = Env.Make();
	UseThreadRunner(ConnectEnv);
	{
		FLoreConnection Connection(Settings, TEXT("Lore"), MoveTemp(ConnectEnv));

		bool bResult = true;
		const bool bFirstReturned = RunBounded([&Connection]() { return Connection.Connect(); }, 1.5, bResult);
		TestTrue(TEXT("First Connect returns within the budget while the open blocks"), bFirstReturned);
		TestFalse(TEXT("First Connect is false"), bResult);

		const bool bSecondReturned = RunBounded([&Connection]() { return Connection.Connect(); }, 0.1, bResult);
		TestTrue(TEXT("Second Connect returns at once once the budget is spent"), bSecondReturned);
		TestFalse(TEXT("Second Connect is false"), bResult);

		Gate->Trigger();
	}
	FPlatformProcess::ReturnSynchEventToPool(Gate);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionLateSuccessTest, "System.Virtualization.Lore.Connection.LateSuccess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionLateSuccessTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	FEvent* Gate = FPlatformProcess::GetSynchEventFromPool(true);
	Env.Service.OpenGate = Gate;
	FLoreConnectionSettings Settings = MakeTestSettings();
	Settings.ConnectWaitSeconds = 0.2;
	FLoreConnectionEnvironment ConnectEnv = Env.Make();
	UseThreadRunner(ConnectEnv);
	{
		FLoreConnection Connection(Settings, TEXT("Lore"), MoveTemp(ConnectEnv));

		bool bResult = true;
		const bool bReturned = RunBounded([&Connection]() { return Connection.Connect(); }, 1.5, bResult);
		TestTrue(TEXT("Connect returns within the budget while the open blocks"), bReturned);
		TestFalse(TEXT("Connect is false while the open blocks"), bResult);

		Gate->Trigger();
		bool bConnected = false;
		for (int32 Attempt = 0; Attempt < 100 && !bConnected; ++Attempt)
		{
			RunBounded([&Connection]() { return Connection.Connect(); }, 1.0, bConnected);
			if (!bConnected)
			{
				FPlatformProcess::Sleep(0.01f);
			}
		}
		TestTrue(TEXT("A call after the open completed is true"), bConnected);
		TestTrue(TEXT("Session is set"), Connection.GetSession().IsValid());
	}
	FPlatformProcess::ReturnSynchEventToPool(Gate);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionRetryIntervalTest, "System.Virtualization.Lore.Connection.RetryInterval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionRetryIntervalTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	Env.Clock = 100.0;
	Env.Service.OpenError = TEXT("no route");
	FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());

	TestFalse(TEXT("First Connect fails"), Connection.Connect());
	TestEqual(TEXT("One job"), Env.JobsStarted, 1);

	Env.Service.OpenError.Reset();
	Env.Clock += LoreReconnectIntervalSeconds - 1.0;
	TestFalse(TEXT("Connect before the interval fails"), Connection.Connect());
	TestEqual(TEXT("No second job before the interval"), Env.JobsStarted, 1);

	Env.Clock += 2.0;
	Connection.Connect();
	TestEqual(TEXT("One more job after the interval"), Env.JobsStarted, 2);
	TestTrue(TEXT("The retry connected"), Connection.GetSession().IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionRetryAfterLoginTest, "System.Virtualization.Lore.Connection.RetryAfterLogin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionRetryAfterLoginTest::RunTest(const FString&)
{
	for (const ELoreLoginState Missing : { ELoreLoginState::NotLoggedIn, ELoreLoginState::Expired })
	{
		FLoreConnectionTestEnv Env;
		Env.Clock = 100.0;
		Env.Service.LoginState = Missing;
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());

		TestFalse(TEXT("Connect fails without a login"), Connection.Connect());
		TestEqual(TEXT("One job"), Env.JobsStarted, 1);
		TestFalse(TEXT("A call right after it fails too"), Connection.Connect());
		TestEqual(TEXT("And starts no job: the login store is read once a second at most"), Env.JobsStarted, 1);

		// The user logs in from a terminal and retries, long before the reconnect interval has passed.
		Env.Service.LoginState = ELoreLoginState::LoggedIn;
		Env.Clock += 2.0;
		TestTrue(TEXT("The retry after the login connects"), Connection.Connect());
		TestEqual(TEXT("With a second job"), Env.JobsStarted, 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionRequiredWaitsOnEveryAttemptTest, "System.Virtualization.Lore.Connection.RequiredWaitsOnEveryAttempt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionRequiredWaitsOnEveryAttemptTest::RunTest(const FString&)
{
	// What a Retry in the manager's dialog comes down to: a second attempt, after the first one used up the wait.
	AddExpectedErrorPlain(TEXT("Lore backend unavailable: no route"));
	for (const bool bRequired : { true, false })
	{
		FLoreConnectionTestEnv Env;
		Env.Clock = 100.0;
		FEvent* Gate = FPlatformProcess::GetSynchEventFromPool(true);
		Env.Service.OpenGate = Gate;
		Env.Service.OpenError = TEXT("no route");
		FLoreConnectionSettings Settings = MakeTestSettings();
		Settings.bRequired = bRequired;
		Settings.ConnectWaitSeconds = 0.3;
		FLoreConnectionEnvironment ConnectEnv = Env.Make();
		UseThreadRunner(ConnectEnv);
		{
			FLoreConnection Connection(Settings, TEXT("Lore"), MoveTemp(ConnectEnv));

			bool bResult = true;
			TestTrue(TEXT("The first attempt returns within the wait while the open blocks"),
				RunBounded([&Connection]() { return Connection.Connect(); }, 1.5, bResult));
			TestFalse(TEXT("The first attempt is false"), bResult);
			Gate->Trigger();
			for (int32 Poll = 0; Poll < 200 && Connection.GetLastFailure() != ELoreConnectFailure::SessionOpenFailed; ++Poll)
			{
				FPlatformProcess::Sleep(0.01f);
			}
			TestEqual(TEXT("The first attempt failed"), Connection.GetLastFailure(), ELoreConnectFailure::SessionOpenFailed);

			// The second attempt can succeed, but its open takes a moment.
			Gate->Reset();
			Env.Service.OpenError.Reset();
			Env.Clock += LoreReconnectIntervalSeconds + 1.0;
			TFuture<void> Opener = Async(EAsyncExecution::Thread, [Gate]()
			{
				FPlatformProcess::Sleep(0.1f);
				Gate->Trigger();
			});
			TestTrue(TEXT("The second attempt returns"), RunBounded([&Connection]() { return Connection.Connect(); }, 1.5, bResult));
			if (bRequired)
			{
				TestTrue(TEXT("Required: the second attempt waits for its connect job again"), bResult);
			}
			else
			{
				TestFalse(TEXT("Not required: the wait is spent for the whole session, the second attempt does not block"), bResult);
			}
			Opener.Wait();
		}
		FPlatformProcess::ReturnSynchEventToPool(Gate);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionOneLogLineTest, "System.Virtualization.Lore.Connection.OneLogLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionOneLogLineTest::RunTest(const FString&)
{
	for (const bool bRequired : { true, false })
	{
		FLoreConnectionTestEnv Env;
		Env.Clock = 100.0;
		Env.Service.LoginState = ELoreLoginState::NotLoggedIn;
		FLoreConnectionSettings Settings = MakeTestSettings();
		Settings.bRequired = bRequired;
		// Exactly one line above Verbose, at the level for Required; a second one would fail the test.
		const TCHAR* const DebugName = bRequired ? TEXT("LoreRequired") : TEXT("LoreOptional");
		const FString Line = FString::Printf(TEXT("[%s] Lore backend unavailable"), DebugName);
		AddExpectedMessagePlain(Line, bRequired ? ELogVerbosity::Error : ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1);
		FLoreConnection Connection(Settings, DebugName, Env.Make());

		for (int32 Call = 0; Call < 5; ++Call)
		{
			TestFalse(TEXT("Call fails"), Connection.Connect());
			Env.Clock += LoreReconnectIntervalSeconds + 1.0;
		}

		TestEqual(TEXT("Every call ran a failing job"), Env.JobsStarted, 5);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionFirstFailureIsShownTest, "System.Virtualization.Lore.Connection.FirstFailureIsShown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionFirstFailureIsShownTest::RunTest(const FString&)
{
	for (const bool bInteractive : { true, false })
	{
		FLoreConnectionTestEnv Env;
		Env.Clock = 100.0;
		Env.bInteractive = bInteractive;
		Env.Service.OpenError = TEXT("no route");
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		ConnectRounds(Connection, Env, 3);
		TestEqual(TEXT("Three failing jobs"), Env.JobsStarted, 3);
		TestEqual(TEXT("Only the first failure is shown, and only to an interactive user"), Env.ShownFailures.Num(), bInteractive ? 1 : 0);
		TestTrue(TEXT("With its reason"), !bInteractive || Env.ShownFailures[0].Contains(TEXT("no route")));
	}
	{
		FLoreConnection::ResetNotificationFlagForTesting();
		FLoreConnectionTestEnv Env;
		Env.bInteractive = true;
		Env.Service.LoginState = ELoreLoginState::NotLoggedIn;
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		Connection.Connect();
		TestTrue(TEXT("A missing login says how to log in"), Env.ShownFailures.Num() == 1
			&& Env.ShownFailures[0].Contains(TEXT("lore login lores://host")));
		FLoreConnection::ResetNotificationFlagForTesting();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionShutdownIsQuietTest, "System.Virtualization.Lore.Connection.ShutdownIsQuiet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionShutdownIsQuietTest::RunTest(const FString&)
{
	// A required backend and an interactive user: any other failure would be an error line and a message. An error
	// line fails the test by itself.
	FLoreConnectionSettings Settings = MakeTestSettings();
	Settings.bRequired = true;
	{
		FLoreConnectionTestEnv Env;
		Env.bInteractive = true;
		Env.Service.UnavailableReason = LoreShuttingDownError;
		FLoreConnection Connection(Settings, TEXT("Lore"), Env.Make());
		TestFalse(TEXT("No connection while Lore shuts down"), Connection.Connect());
		TestEqual(TEXT("Unavailable for shutdown: nothing shown"), Env.ShownFailures.Num(), 0);
	}
	{
		FLoreConnectionTestEnv Env;
		Env.bInteractive = true;
		Env.Service.OpenError = LoreShuttingDownError;
		FLoreConnection Connection(Settings, TEXT("Lore"), Env.Make());
		TestFalse(TEXT("No connection when the open ends for shutdown"), Connection.Connect());
		TestEqual(TEXT("Open ended for shutdown: nothing shown"), Env.ShownFailures.Num(), 0);
	}
	{
		FLoreConnectionTestEnv Env;
		Env.bInteractive = true;
		FLoreConnection Connection(Settings, TEXT("Lore"), Env.Make());
		TestTrue(TEXT("Connected first"), Connection.Connect());
		Connection.ReportTransportFailure(Connection.GetSession(), LoreShuttingDownError);
		TestFalse(TEXT("The session is dropped"), Connection.GetSession().IsValid());
		TestEqual(TEXT("Call ended for shutdown: nothing shown"), Env.ShownFailures.Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionTransportFailureDisconnectsTest, "System.Virtualization.Lore.Connection.TransportFailureDisconnects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionTransportFailureDisconnectsTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	Env.Clock = 100.0;
	FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
	TestTrue(TEXT("Connected first"), Connection.Connect());
	TestEqual(TEXT("One job"), Env.JobsStarted, 1);

	Connection.ReportTransportFailure(Connection.GetSession(), TEXT("Disconnected from server"));
	TestFalse(TEXT("Connect is false at once"), Connection.Connect());
	TestFalse(TEXT("Session is null"), Connection.GetSession().IsValid());
	TestEqual(TEXT("Reason is TransportError"), Connection.GetLastFailure(), ELoreConnectFailure::TransportError);

	Env.Clock += LoreReconnectIntervalSeconds - 1.0;
	TestFalse(TEXT("Still false before the interval"), Connection.Connect());
	TestEqual(TEXT("No job before the interval"), Env.JobsStarted, 1);

	Env.Clock += 2.0;
	TestTrue(TEXT("Connect is true after the interval"), Connection.Connect());
	TestEqual(TEXT("One job after the interval"), Env.JobsStarted, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionStaleFailureKeepsNewSessionTest, "System.Virtualization.Lore.Connection.StaleFailureKeepsNewSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionStaleFailureKeepsNewSessionTest::RunTest(const FString&)
{
	FLoreConnectionTestEnv Env;
	const TSharedRef<FFakeLoreRemote> Newer = MakeShared<FFakeLoreRemote>();
	FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
	TestTrue(TEXT("Connected first"), Connection.Connect());
	const TSharedPtr<ILoreSession> Older = Connection.GetSession();
	Connection.ReportTransportFailure(Older, TEXT("Disconnected from server"));

	Env.Service.Remote = Newer;
	Env.Clock += LoreReconnectIntervalSeconds + 1.0;
	TestTrue(TEXT("Reconnected"), Connection.Connect());
	const int32 JobsBefore = Env.JobsStarted;

	Connection.ReportTransportFailure(Older, TEXT("Disconnected from server"));
	TestTrue(TEXT("The newer session is still current"), Connection.GetSession().IsValid() && Connection.GetSession() != Older);
	TestEqual(TEXT("The newer session is not closed"), Newer->NumCloseCalls(), 0);
	TestEqual(TEXT("No failure recorded"), Connection.GetLastFailure(), ELoreConnectFailure::None);
	TestTrue(TEXT("Connect stays true"), Connection.Connect());
	TestEqual(TEXT("No reconnect job"), Env.JobsStarted, JobsBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionDroppedSessionsAreClosedTest, "System.Virtualization.Lore.Connection.DroppedSessionsAreClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionDroppedSessionsAreClosedTest::RunTest(const FString&)
{
	{
		FLoreConnectionTestEnv Env;
		const TSharedRef<FFakeLoreRemote> First = Env.Service.Remote;
		const TSharedRef<FFakeLoreRemote> Second = MakeShared<FFakeLoreRemote>();
		{
			FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
			TestTrue(TEXT("Connected first"), Connection.Connect());
			TestEqual(TEXT("Adopted session stays open"), First->NumCloseCalls(), 0);

			Connection.ReportTransportFailure(Connection.GetSession(), TEXT("Disconnected from server"));
			TestEqual(TEXT("Transport failure closes the dropped session"), First->NumCloseCalls(), 1);

			Env.Service.Remote = Second;
			Env.Clock += LoreReconnectIntervalSeconds + 1.0;
			TestTrue(TEXT("Reconnected"), Connection.Connect());
			TestEqual(TEXT("Reconnected session stays open"), Second->NumCloseCalls(), 0);
		}
		TestEqual(TEXT("Destruction closes the held session"), Second->NumCloseCalls(), 1);
		TestEqual(TEXT("Destruction does not close the dropped session again"), First->NumCloseCalls(), 1);
	}
	{
		FLoreConnectionTestEnv Env;
		const TSharedRef<FFakeLoreRemote> First = Env.Service.Remote;
		const TSharedRef<FFakeLoreRemote> Late = MakeShared<FFakeLoreRemote>();
		{
			FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
			TestTrue(TEXT("Late job: connected first"), Connection.Connect());
			Connection.ReportTransportFailure(Connection.GetSession(), TEXT("Disconnected from server"));

			Env.bManualRunner = true;
			Env.Service.Remote = Late;
			Env.Clock += LoreReconnectIntervalSeconds + 1.0;
			Connection.Connect();
			TestEqual(TEXT("Late job: reconnect job queued"), Env.Pending.Num(), 1);
		}
		Env.RunPending();
		TestEqual(TEXT("Late job: its session is opened"), Env.Service.OpenCalls.load(), 2);
		TestEqual(TEXT("Late job: its session is closed, not adopted"), Late->NumCloseCalls(), 1);
		TestEqual(TEXT("Late job: the first session closed once"), First->NumCloseCalls(), 1);
	}
	{
		FLoreConnectionTestEnv Env;
		Env.Service.Remote->SetTransportFailure(true);
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), Env.Make());
		TestFalse(TEXT("Probe failed: Connect"), Connection.Connect());
		TestEqual(TEXT("Probe failed: session closed"), Env.Service.Remote->NumCloseCalls(), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionNeverCallsLoginTest, "System.Virtualization.Lore.Connection.NeverCallsLogin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionNeverCallsLoginTest::RunTest(const FString&)
{
	// A required backend that cannot connect logs an error.
	AddExpectedErrorPlain(TEXT("Lore backend unavailable"), EAutomationExpectedErrorFlags::Contains, 0);
	for (const ELoreLoginState State : { ELoreLoginState::LoggedIn, ELoreLoginState::Expired, ELoreLoginState::NotLoggedIn,
		ELoreLoginState::Unknown })
	{
		for (const bool bInteractive : { true, false })
		{
			for (const bool bRequired : { true, false })
			{
				FLoreConnection::ResetNotificationFlagForTesting();
				FLoreConnectionTestEnv Env;
				Env.bInteractive = bInteractive;
				Env.Service.LoginState = State;
				FLoreConnectionSettings Settings = MakeTestSettings();
				Settings.bRequired = bRequired;
				FNotificationCapture Capture;
				FLoreConnectionEnvironment ConnectEnv = Env.Make();
				Capture.Attach(ConnectEnv);
				FLoreConnection Connection(Settings, TEXT("Lore"), MoveTemp(ConnectEnv));

				Connection.Connect();
				TestEqual(TEXT("No login started by connecting"), Env.Service.LoginCalls.load(), 0);

				const bool bExpectNotification = bInteractive
					&& (State == ELoreLoginState::Expired || (State == ELoreLoginState::NotLoggedIn && bRequired));
				if (bExpectNotification)
				{
					TestTrue(TEXT("The notification offered a Log in action"), Capture.Invoke());
					TestEqual(TEXT("One login, started only by the action"), Env.Service.LoginCalls.load(), 1);
				}
			}
		}
	}
	FLoreConnection::ResetNotificationFlagForTesting();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionNoNotifyUnattendedTest, "System.Virtualization.Lore.Connection.NoNotifyUnattended",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionNoNotifyUnattendedTest::RunTest(const FString&)
{
	// A required backend that cannot connect logs an error.
	AddExpectedErrorPlain(TEXT("Lore backend unavailable"), EAutomationExpectedErrorFlags::Contains, 0);
	for (const ELoreLoginState State : { ELoreLoginState::Expired, ELoreLoginState::NotLoggedIn })
	{
		FLoreConnectionSettings Settings = MakeTestSettings();
		Settings.bRequired = true;
		for (const bool bInteractive : { false, true })
		{
			FLoreConnection::ResetNotificationFlagForTesting();
			FLoreConnectionTestEnv Env;
			Env.bInteractive = bInteractive;
			Env.Service.LoginState = State;
			FLoreConnection Connection(Settings, TEXT("Lore"), Env.Make());
			Connection.Connect();
			TestEqual(bInteractive ? TEXT("Interactive control notifies") : TEXT("Unattended never notifies"), Env.NotificationCount,
				bInteractive ? 1 : 0);
		}
	}
	FLoreConnection::ResetNotificationFlagForTesting();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionNoNotifyNotLoggedInOptionalTest, "System.Virtualization.Lore.Connection.NoNotifyNotLoggedInOptional",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionNoNotifyNotLoggedInOptionalTest::RunTest(const FString&)
{
	// A required backend that cannot connect logs an error.
	AddExpectedErrorPlain(TEXT("Lore backend unavailable"), EAutomationExpectedErrorFlags::Contains, 0);
	for (const bool bRequired : { false, true })
	{
		FLoreConnection::ResetNotificationFlagForTesting();
		FLoreConnectionTestEnv Env;
		Env.bInteractive = true;
		Env.Service.LoginState = ELoreLoginState::NotLoggedIn;
		FLoreConnectionSettings Settings = MakeTestSettings();
		Settings.bRequired = bRequired;
		FLoreConnection Connection(Settings, TEXT("Lore"), Env.Make());
		Connection.Connect();
		TestEqual(bRequired ? TEXT("Required control notifies") : TEXT("Optional never notifies"), Env.NotificationCount, bRequired ? 1 : 0);
	}
	FLoreConnection::ResetNotificationFlagForTesting();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionNotifyOnceTest, "System.Virtualization.Lore.Connection.NotifyOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionNotifyOnceTest::RunTest(const FString&)
{
	// A required backend that cannot connect logs an error.
	AddExpectedErrorPlain(TEXT("Lore backend unavailable"), EAutomationExpectedErrorFlags::Contains, 0);
	for (const ELoreLoginState State : { ELoreLoginState::Expired, ELoreLoginState::NotLoggedIn })
	{
		FLoreConnection::ResetNotificationFlagForTesting();
		FLoreConnectionTestEnv Env;
		Env.bInteractive = true;
		Env.Service.LoginState = State;
		FLoreConnectionSettings Settings = MakeTestSettings();
		Settings.bRequired = true;
		FNotificationCapture Capture;
		FLoreConnectionEnvironment ConnectEnv = Env.Make();
		Capture.Attach(ConnectEnv);
		FLoreConnection Connection(Settings, TEXT("Lore"), MoveTemp(ConnectEnv));

		bool bIgnored = false;
		RunBounded([&]() { ConnectRounds(Connection, Env, 3); return true; }, 5.0, bIgnored);
		TestEqual(TEXT("One notification after three failing rounds on a worker thread"), Capture.Count.load(), 1);

		FLoreConnectionTestEnv OtherEnv;
		OtherEnv.bInteractive = true;
		OtherEnv.Service.LoginState = State;
		FLoreConnection Other(Settings, TEXT("Lore"), OtherEnv.Make());
		Other.Connect();
		TestEqual(TEXT("A second connection in the same process does not notify"), OtherEnv.NotificationCount, 0);
	}
	FLoreConnection::ResetNotificationFlagForTesting();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionLoginActionReconnectsTest, "System.Virtualization.Lore.Connection.LoginActionReconnects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionLoginActionReconnectsTest::RunTest(const FString&)
{
	FLoreConnection::ResetNotificationFlagForTesting();
	FLoreConnectionTestEnv Env;
	Env.bInteractive = true;
	Env.bManualRunner = true;
	Env.Service.LoginState = ELoreLoginState::Expired;
	FLoreConnectionSettings Settings = MakeTestSettings();
	Settings.ConnectWaitSeconds = 0.05;
	FNotificationCapture Capture;
	FLoreConnectionEnvironment ConnectEnv = Env.Make();
	Capture.Attach(ConnectEnv);
	FLoreConnection Connection(Settings, TEXT("Lore"), MoveTemp(ConnectEnv));

	TestFalse(TEXT("Connect is false while the job is queued"), Connection.Connect());
	Env.RunPending();
	TestEqual(TEXT("The Expired job notified"), Capture.Count.load(), 1);
	TestFalse(TEXT("Still not connected"), Connection.Connect());

	Env.Service.LoginState = ELoreLoginState::LoggedIn;
	TestTrue(TEXT("The notification offered a Log in action"), Capture.Invoke());
	TestEqual(TEXT("The action itself does not log in; it queues the login"), Env.Service.LoginCalls.load(), 0);
	for (int32 Pass = 0; Pass < 4 && Env.Pending.Num() > 0; ++Pass)
	{
		Env.RunPending();
	}
	TestEqual(TEXT("One login on the runner"), Env.Service.LoginCalls.load(), 1);
	TestTrue(TEXT("The job reran and connected"), Connection.Connect());
	TestTrue(TEXT("Session is set"), Connection.GetSession().IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionLoginFailureIsLoggedTest, "System.Virtualization.Lore.Connection.LoginFailureIsLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionLoginFailureIsLoggedTest::RunTest(const FString&)
{
	AddExpectedMessagePlain(TEXT("Lore login failed: browser closed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FLoreConnection::ResetNotificationFlagForTesting();
	FLoreConnectionTestEnv Env;
	Env.bInteractive = true;
	Env.bManualRunner = true;
	// A stored login whose session has expired, and a browser login that fails.
	Env.Service.LoginState = ELoreLoginState::Expired;
	Env.Service.LoginError = TEXT("browser closed");
	FLoreConnectionEnvironment ConnectEnv = Env.Make();
	FNotificationCapture Capture;
	Capture.Attach(ConnectEnv);
	FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), MoveTemp(ConnectEnv));

	Connection.Connect();
	Env.RunPending();
	TestTrue(TEXT("The notification offered a Log in action"), Capture.Invoke());
	for (int32 Pass = 0; Pass < 4 && Env.Pending.Num() > 0; ++Pass)
	{
		Env.RunPending();
	}
	TestEqual(TEXT("The login ran"), Env.Service.LoginCalls.load(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionOneLoginAtATimeTest, "System.Virtualization.Lore.Connection.OneLoginAtATime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionOneLoginAtATimeTest::RunTest(const FString&)
{
	FLoreConnection::ResetNotificationFlagForTesting();
	FLoreConnectionTestEnv Env;
	Env.bInteractive = true;
	Env.Service.LoginState = ELoreLoginState::Expired;
	FEvent* Entered = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Release = FPlatformProcess::GetSynchEventFromPool(true);
	Env.Service.LoginEntered = Entered;
	Env.Service.LoginGate = Release;

	// The first click runs its login on a thread, where the fake holds it open; later clicks run inline.
	std::atomic<bool> bOnThread{ false };
	TFuture<void> FirstLogin;
	FNotificationCapture Capture;
	FLoreConnectionEnvironment ConnectEnv = Env.Make();
	ConnectEnv.RunAsync = [&](TUniqueFunction<void()> Job)
	{
		if (bOnThread.exchange(false))
		{
			FirstLogin = Async(EAsyncExecution::Thread, MoveTemp(Job));
		}
		else
		{
			Job();
		}
	};
	Capture.Attach(ConnectEnv);
	{
		FLoreConnection Connection(MakeTestSettings(), TEXT("Lore"), MoveTemp(ConnectEnv));
		Connection.Connect();
		TestEqual(TEXT("The Expired job notified"), Capture.Count.load(), 1);

		bOnThread = true;
		TestTrue(TEXT("The notification offered a Log in action"), Capture.Invoke());
		const bool bEntered = Entered->Wait(FTimespan::FromSeconds(10));
		TestTrue(TEXT("First login started"), bEntered);
		if (bEntered)
		{
			Capture.Invoke();
			TestEqual(TEXT("A second click during a pending login starts no login"), Env.Service.LoginCalls.load(), 1);
		}

		// The gate stays set and open: the pending login may still be reading it.
		Env.Service.LoginState = ELoreLoginState::LoggedIn;
		Release->Trigger();
		FirstLogin.Wait();
		TestTrue(TEXT("The first login reconnected"), Connection.GetSession().IsValid());

		Capture.Invoke();
		TestEqual(TEXT("A click after the first login finished starts a login"), Env.Service.LoginCalls.load(), 2);
	}
	FPlatformProcess::ReturnSynchEventToPool(Entered);
	FPlatformProcess::ReturnSynchEventToPool(Release);
	FLoreConnection::ResetNotificationFlagForTesting();
	return true;
}

#if UE_VA_WITH_SLATE
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreConnectionLoginNotificationInfoTest, "System.Virtualization.Lore.Connection.LoginNotificationInfo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreConnectionLoginNotificationInfoTest::RunTest(const FString& Parameters)
{
	int32 LogInCalls = 0;
	int32 DismissCalls = 0;
	const FText Message = FText::FromString(TEXT("Needs login"));
	FNotificationInfo Info = Private::MakeLoreLoginNotificationInfo(Message, [&LogInCalls]() { ++LogInCalls; },
		[&DismissCalls]() { ++DismissCalls; });

	TestEqual(TEXT("Message"), Info.Text.Get().ToString(), Message.ToString());
	TestFalse(TEXT("Stays up while pending"), Info.bFireAndForget);
	TestEqual(TEXT("Exactly two buttons"), Info.ButtonDetails.Num(), 2);
	if (Info.ButtonDetails.Num() == 2)
	{
		Info.ButtonDetails[0].Callback.ExecuteIfBound();
		TestEqual(TEXT("First button runs the log in callback once"), LogInCalls, 1);
		TestEqual(TEXT("Log in does not dismiss"), DismissCalls, 0);
		Info.ButtonDetails[1].Callback.ExecuteIfBound();
		TestEqual(TEXT("Second button dismisses once"), DismissCalls, 1);
	}
	return true;
}
#endif // UE_VA_WITH_SLATE

} // namespace UE::Virtualization

#endif
