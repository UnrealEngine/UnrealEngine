// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VirtualizationLoreConnection.h"

#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Logging/MessageLog.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopedSlowTask.h"
#include "Tasks/Task.h"
#include "VirtualizationManager.h"
#include "VirtualizationUtilities.h"

#if UE_VA_WITH_SLATE
#include "Async/Async.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#endif // UE_VA_WITH_SLATE

#include <atomic>

#define LOCTEXT_NAMESPACE "LoreBackend"

namespace UE::Virtualization
{

namespace
{
/** One login prompt per process, however many connections or retries fail. */
std::atomic<bool> bLoginNotificationShown{ false };

/** One browser login at a time in the process: a second one would open a second browser page. */
std::atomic<bool> bLoginInFlight{ false };

/** An id of twenty 0xFF bytes: asking for it shows whether the remote answers. */
FIoHash MakeProbeId()
{
	FIoHash::ByteArray Bytes;
	FMemory::Memset(Bytes, 0xFF, sizeof(Bytes));
	return FIoHash(Bytes);
}

/** The message log is written on the game thread only, and not before the editor ticks: too early a message is not shown. */
void ShowFailureInMessageLog(const FText& Message, bool bIsError, const FString& HelpUrl)
{
	const EMessageSeverity::Type Severity = bIsError ? EMessageSeverity::Error : EMessageSeverity::Info;
	const TSharedRef<FTokenizedMessage> Tokenized = FTokenizedMessage::Create(Severity, Message);
	if (!HelpUrl.IsEmpty())
	{
		Tokenized->AddToken(FURLToken::Create(HelpUrl, LOCTEXT("ConnectionHelp", "Additional connection help")));
	}
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Tokenized](float)
	{
		FMessageLog Log("LogVirtualization");
		Log.SuppressLoggingToOutputLog();
		Log.AddMessage(Tokenized);
		return false;
	}));
}

#if UE_VA_WITH_SLATE
/** The login notification on screen, if any. Game thread only. */
TWeakPtr<SNotificationItem> LoginNotificationOnScreen;

/** Queues to the game thread: a notification still on screen goes away, as the login it asks for is no longer needed. */
void HideLoreLoginNotification()
{
	AsyncTask(ENamedThreads::GameThread, []()
	{
		if (TSharedPtr<SNotificationItem> Pinned = LoginNotificationOnScreen.Pin())
		{
			Pinned->SetCompletionState(SNotificationItem::CS_None);
			Pinned->ExpireAndFadeout();
		}
	});
}

/** Queues to the game thread; does nothing when Slate is not running. */
void ShowLoreLoginNotification(const FText& Message, TUniqueFunction<void()> OnLogInClicked)
{
	// The callbacks are copied by the delegates, so the click action is shared.
	TSharedRef<TUniqueFunction<void()>> LogIn = MakeShared<TUniqueFunction<void()>>(MoveTemp(OnLogInClicked));
	AsyncTask(ENamedThreads::GameThread, [Message, LogIn]()
	{
		if (!FSlateApplication::IsInitialized())
		{
			// Nothing was shown, so a later failure may ask again.
			bLoginNotificationShown = false;
			return;
		}

		TSharedRef<TWeakPtr<SNotificationItem>> Item = MakeShared<TWeakPtr<SNotificationItem>>();
		auto Fade = [Item]()
		{
			if (TSharedPtr<SNotificationItem> Pinned = Item->Pin())
			{
				Pinned->SetCompletionState(SNotificationItem::CS_None);
				Pinned->ExpireAndFadeout();
			}
		};
		FNotificationInfo Info = Private::MakeLoreLoginNotificationInfo(
			Message,
			[LogIn, Fade]()
			{
				if (*LogIn)
				{
					(*LogIn)();
				}
				Fade();
			},
			Fade);
		*Item = FSlateNotificationManager::Get().AddNotification(Info);
		LoginNotificationOnScreen = *Item;
		if (TSharedPtr<SNotificationItem> Pinned = Item->Pin())
		{
			Pinned->SetCompletionState(SNotificationItem::CS_Pending);
		}
	});
}
#endif // UE_VA_WITH_SLATE
}

#if UE_VA_WITH_SLATE
FNotificationInfo Private::MakeLoreLoginNotificationInfo(const FText& Message, TFunction<void()> OnLogInClicked, TFunction<void()> OnDismissed)
{
	FNotificationInfo Info(Message);
	Info.bFireAndForget = false;
	Info.ExpireDuration = 0.0f;
	Info.FadeOutDuration = 1.0f;
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("LogInButton", "Log in"),
		LOCTEXT("LogInButtonTooltip", "Open the browser to log in to Lore."),
		FSimpleDelegate::CreateLambda(MoveTemp(OnLogInClicked))));
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("DismissButton", "Dismiss"),
		LOCTEXT("DismissButtonTooltip", "Hide this notification."),
		FSimpleDelegate::CreateLambda(MoveTemp(OnDismissed))));
	return Info;
}
#endif // UE_VA_WITH_SLATE

FLoreConnectionEnvironment FLoreConnectionEnvironment::MakeDefault()
{
	FLoreConnectionEnvironment Env;
	Env.Service = &GetLoreService();
	Env.IsInteractive = []() { return Utils::IsProcessInteractive(); };
	Env.Now = []() { return FPlatformTime::Seconds(); };
	Env.RunAsync = [](TUniqueFunction<void()> Job)
	{
		UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Job));
	};
	// The manager's help URL is read here, on the thread that creates the backend; a failure is reported from a job thread.
	Env.ShowFailure = [HelpUrl = FVirtualizationManager::GetConnectionHelpUrl()](const FText& Message, bool bIsError)
	{
		ShowFailureInMessageLog(Message, bIsError, HelpUrl);
	};
#if UE_VA_WITH_SLATE
	Env.ShowLoginNotification = &ShowLoreLoginNotification;
	Env.HideLoginNotification = &HideLoreLoginNotification;
#endif
	return Env;
}

struct FLoreConnection::FState
{
	FState(const FLoreConnectionSettings& InSettings, FString InDebugName, FLoreConnectionEnvironment InEnv)
		: Settings(InSettings)
		, DebugName(MoveTemp(InDebugName))
		, Env(MoveTemp(InEnv))
	{
	}

	const FLoreConnectionSettings Settings;
	const FString DebugName;
	const FLoreConnectionEnvironment Env;

	mutable FCriticalSection Lock;
	FEventRef JobDone{ EEventMode::ManualReset };
	bool bJobRunning = false;
	double LastAttemptTime = 0.0;
	double WaitSpentSeconds = 0.0;
	bool bLoggedFailure = false;
	/** Set when the connection is destroyed; a job finishing later closes its session instead of keeping it. */
	bool bClosed = false;
	TSharedPtr<ILoreSession> Session;
	ELoreConnectFailure LastFailure = ELoreConnectFailure::None;
	/** What the last failure said, for callers that show the reason to the user. */
	FString LastFailureText;
};

namespace
{
/** A stuck job must not hold up teardown for long; the job keeps its own reference to the state. */
constexpr double DestructorWaitSeconds = 1.0;
}

FLoreConnection::FLoreConnection(const FLoreConnectionSettings& InSettings, FString InDebugName, FLoreConnectionEnvironment InEnv)
	: State(MakeShared<FState>(InSettings, MoveTemp(InDebugName), MoveTemp(InEnv)))
{
}

FLoreConnection::~FLoreConnection()
{
	bool bWait;
	{
		FScopeLock ScopeLock(&State->Lock);
		bWait = State->bJobRunning;
	}
	if (bWait)
	{
		State->JobDone->Wait(FTimespan::FromSeconds(DestructorWaitSeconds));
	}

	TSharedPtr<ILoreSession> Dropped;
	{
		FScopeLock ScopeLock(&State->Lock);
		State->bClosed = true;
		Dropped = MoveTemp(State->Session);
	}
	if (Dropped)
	{
		Dropped->Close();
	}
}

void FLoreConnection::Start()
{
	StartJob(State, false);
}

bool FLoreConnection::Connect()
{
	StartJob(State, false);

	double Remaining;
	bool bRunning;
	{
		FScopeLock ScopeLock(&State->Lock);
		bRunning = State->bJobRunning;
		Remaining = State->Settings.ConnectWaitSeconds - State->WaitSpentSeconds;
	}
	if (bRunning && Remaining > 0.0)
	{
		// On the game thread the editor stands still for the wait, so say what it waits for. Does nothing on other threads.
		FScopedSlowTask SlowTask(1.0f, LOCTEXT("Connecting", "Connecting to Lore payload storage..."));
		SlowTask.EnterProgressFrame(1.0f);
		SlowTask.ForceRefresh();

		const double Start = FPlatformTime::Seconds();
		const bool bJobDone = State->JobDone->Wait(FTimespan::FromSeconds(Remaining));
		const double Spent = FPlatformTime::Seconds() - Start;
		if (!bJobDone)
		{
			UE_LOGF(LogVirtualization, Display, "[%ls] Connecting to Lore timed out after %.1f seconds; the attempt continues in the background",
				*State->DebugName, Remaining);
		}
		FScopeLock ScopeLock(&State->Lock);
		State->WaitSpentSeconds += Spent;
	}

	FScopeLock ScopeLock(&State->Lock);
	return State->Session.IsValid();
}

void FLoreConnection::StartJob(const TSharedRef<FState>& State, bool bIgnoreRetryInterval)
{
	{
		FScopeLock ScopeLock(&State->Lock);
		if (State->bJobRunning || State->Session.IsValid())
		{
			return;
		}
		// Whether a login is there is read from the local login store, so that is looked at again after a second and a user
		// who logged in meanwhile is not kept waiting. Every other failure costs a round trip to the remote.
		const bool bLoginMissing = State->LastFailure == ELoreConnectFailure::NotLoggedIn;
		const double Interval = bLoginMissing ? LoreLoginRecheckIntervalSeconds : LoreReconnectIntervalSeconds;
		const double Now = State->Env.Now();
		if (!bIgnoreRetryInterval && State->LastFailure != ELoreConnectFailure::None && Now - State->LastAttemptTime < Interval)
		{
			return;
		}
		State->bJobRunning = true;
		State->LastAttemptTime = Now;
		State->JobDone->Reset();
		if (State->Settings.bRequired)
		{
			// Nothing works without a required backend, so every attempt may be waited for: a retry by the user then
			// waits for its own attempt. An optional backend never blocks for more than the one wait in a session.
			State->WaitSpentSeconds = 0.0;
		}
	}
	State->Env.RunAsync([State]() { RunJob(State); });
}

void FLoreConnection::NotifyLoginNeeded(const TSharedRef<FState>& State, ELoreLoginState Login)
{
	const bool bWanted = Login == ELoreLoginState::Expired || (Login == ELoreLoginState::NotLoggedIn && State->Settings.bRequired);
	if (!bWanted || !State->Env.ShowLoginNotification || !State->Env.IsInteractive() || bLoginNotificationShown.exchange(true))
	{
		return;
	}

	// Only queued: the login can stay pending for minutes and nothing waits for it, shutdown included.
	State->Env.ShowLoginNotification(
		LOCTEXT("LoginNeeded", "Lore payload storage needs a login."),
		[State]()
		{
			State->Env.RunAsync([State]()
			{
				if (bLoginInFlight.exchange(true))
				{
					return;
				}
				ON_SCOPE_EXIT { bLoginInFlight = false; };

				FString Error;
				if (!State->Env.Service->LoginInteractive(State->Settings.RemoteUrl, Error))
				{
					UE_LOGF(LogVirtualization, Warning, "[%ls] Lore login failed: %ls", *State->DebugName, *Error);
					return;
				}
				StartJob(State, true);
			});
		});
}

void FLoreConnection::RunJob(const TSharedRef<FState>& State)
{
	ILoreService& Service = *State->Env.Service;
	FString Reason;
	if (!Service.IsAvailable(Reason))
	{
		Fail(State, ELoreConnectFailure::Unavailable, Reason);
	}
	else if (const ELoreLoginState Login = Service.GetLoginState(State->Settings.RemoteUrl);
		Login == ELoreLoginState::NotLoggedIn || Login == ELoreLoginState::Expired)
	{
		const TCHAR* const What = Login == ELoreLoginState::Expired ? TEXT("the login has expired") : TEXT("not logged in");
		Fail(State, ELoreConnectFailure::NotLoggedIn, FString::Printf(TEXT("%s; log in with 'lore login %s'"), What, *State->Settings.RemoteUrl));
		NotifyLoginNeeded(State, Login);
	}
	else
	{
		TSharedPtr<ILoreSession> NewSession = Service.OpenSession(State->Settings.RemoteUrl, State->Settings.RepositoryName, Reason);
		if (!NewSession.IsValid())
		{
			Fail(State, ELoreConnectFailure::SessionOpenFailed, Reason);
		}
		else
		{
			const FIoHash ProbeId[] = { MakeProbeId() };
			TArray<ELoreItemStatus> ProbeStatus;
			// An error for the probe id alone still means that the remote does not serve lookups.
			if (!NewSession->DoPayloadsExist(ProbeId, ProbeStatus, Reason) || ProbeStatus.Contains(ELoreItemStatus::Error))
			{
				if (Reason.IsEmpty())
				{
					Reason = TEXT("the remote answered the probe lookup with an error");
				}
				NewSession->Close();
				Fail(State, ELoreConnectFailure::Unreachable, Reason);
			}
			else
			{
				{
					FScopeLock ScopeLock(&State->Lock);
					if (!State->bClosed)
					{
						State->Session = MoveTemp(NewSession);
						State->LastFailure = ELoreConnectFailure::None;
					}
					State->bJobRunning = false;
					State->JobDone->Trigger();
				}
				if (NewSession)
				{
					NewSession->Close();
				}
				else
				{
					UE_LOGF(LogVirtualization, Display, "[%ls] Connected to Lore remote '%ls', repository '%ls'", *State->DebugName,
						*State->Settings.RemoteUrl, *State->Settings.RepositoryName);
					// The user may have logged in from a terminal while the notification was waiting to be seen.
					if (State->Env.HideLoginNotification)
					{
						State->Env.HideLoginNotification();
					}
				}
			}
		}
	}
}

void FLoreConnection::Fail(const TSharedRef<FState>& State, ELoreConnectFailure Reason, const FString& Detail)
{
	LogFailure(*State, FString::Printf(TEXT("[%s] Lore backend unavailable: %s"), *State->DebugName, *Detail), Detail == LoreShuttingDownError);
	FScopeLock ScopeLock(&State->Lock);
	State->LastFailure = Reason;
	State->LastFailureText = Detail;
	State->bJobRunning = false;
	State->JobDone->Trigger();
}

void FLoreConnection::LogFailure(FState& State, const FString& Line, bool bShuttingDown)
{
	// Nothing is wrong with the backend when the process shuts down under it, and nobody is left to read a message.
	if (bShuttingDown)
	{
		UE_LOGF(LogVirtualization, Verbose, "%ls", *Line);
		return;
	}
	bool bFirst;
	{
		FScopeLock ScopeLock(&State.Lock);
		bFirst = !State.bLoggedFailure;
		State.bLoggedFailure = true;
	}
	// Only the first failure of a connection is loud; the reconnect attempts would repeat it every minute.
	if (!bFirst)
	{
		UE_LOGF(LogVirtualization, Verbose, "%ls", *Line);
		return;
	}
	if (State.Settings.bRequired)
	{
		UE_LOGF(LogVirtualization, Error, "%ls", *Line);
	}
	else
	{
		UE_LOGF(LogVirtualization, Display, "%ls", *Line);
	}
	if (State.Env.ShowFailure && State.Env.IsInteractive())
	{
		State.Env.ShowFailure(FText::FromString(Line), State.Settings.bRequired);
	}
}

TSharedPtr<ILoreSession> FLoreConnection::GetSession() const
{
	FScopeLock ScopeLock(&State->Lock);
	return State->Session;
}

void FLoreConnection::ReportTransportFailure(const TSharedPtr<ILoreSession>& FailedSession, const FString& Error)
{
	TSharedPtr<ILoreSession> Dropped;
	{
		FScopeLock ScopeLock(&State->Lock);
		if (FailedSession.IsValid() && State->Session == FailedSession)
		{
			Dropped = MoveTemp(State->Session);
			State->LastFailure = ELoreConnectFailure::TransportError;
			State->LastFailureText = Error;
			State->LastAttemptTime = State->Env.Now();
		}
	}
	if (!Dropped)
	{
		UE_LOGF(LogVirtualization, Verbose, "[%ls] Lore failure on a session that is no longer current: %ls", *State->DebugName, *Error);
		return;
	}
	// Waits for calls still running on it; later calls on it fail with "session closed".
	Dropped->Close();
	LogFailure(*State, FString::Printf(TEXT("[%s] Lore connection lost: %s"), *State->DebugName, *Error), Error == LoreShuttingDownError);
}

void FLoreConnection::ReportItemFailure(const FString& Error)
{
	const TCHAR* const Reason = Error.IsEmpty() ? TEXT("Lore gave no reason") : *Error;
	LogFailure(*State, FString::Printf(TEXT("[%s] Lore left payloads without an answer: %s"), *State->DebugName, Reason),
		Error == LoreShuttingDownError);
}

void FLoreConnection::ResetNotificationFlagForTesting()
{
	bLoginNotificationShown = false;
}

ELoreConnectFailure FLoreConnection::GetLastFailure() const
{
	FScopeLock ScopeLock(&State->Lock);
	return State->LastFailure;
}

FString FLoreConnection::GetLastFailureText() const
{
	FScopeLock ScopeLock(&State->Lock);
	return State->LastFailure == ELoreConnectFailure::None ? FString() : State->LastFailureText;
}

} // namespace UE::Virtualization

#undef LOCTEXT_NAMESPACE
