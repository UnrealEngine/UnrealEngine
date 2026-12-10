// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "VirtualizationLoreSession.h"

struct FNotificationInfo;

namespace UE::Virtualization
{

/** After a failed connect attempt the next one starts no sooner than this. */
inline constexpr double LoreReconnectIntervalSeconds = 60.0;
/** The same after an attempt that failed for a missing or expired login, which only reads the local login store. */
inline constexpr double LoreLoginRecheckIntervalSeconds = 1.0;

/** What a config entry of the Lore backend says; see FLoreBackend for the keys. */
struct FLoreConnectionSettings
{
	FString RemoteUrl;
	FString RepositoryName;
	bool bRequired = false;
	double ConnectWaitSeconds = 0.8;
};

enum class ELoreConnectFailure : uint8
{
	None,
	Unavailable,
	NotLoggedIn,
	SessionOpenFailed,
	Unreachable,
	TransportError
};

/** Everything the connect job needs from the outside, so tests can drive it without threads, clocks or Lore. */
struct FLoreConnectionEnvironment
{
	ILoreService* Service = nullptr;
	TFunction<bool()> IsInteractive;
	TFunction<double()> Now;
	TFunction<void(TUniqueFunction<void()>)> RunAsync;
	TFunction<void(const FText& Message, TUniqueFunction<void()> OnLogInClicked)> ShowLoginNotification;
	/** Takes a login notification that is still on screen away, once a connection exists. */
	TFunction<void()> HideLoginNotification;
	/** Puts the first failure of a connection, unless shutdown caused it, where an interactive user finds it without reading the log. */
	TFunction<void(const FText& Message, bool bIsError)> ShowFailure;

	static FLoreConnectionEnvironment MakeDefault();
};

/**
 * Keeps one session to the configured repository: connects in the background, tells the user when a login is
 * missing, and reconnects after a failure. Safe to call from any thread.
 */
class FLoreConnection
{
public:
	FLoreConnection(const FLoreConnectionSettings& Settings, FString DebugName, FLoreConnectionEnvironment Env);
	~FLoreConnection();

	/** Starts the connect job in the background and returns at once. */
	void Start();

	/**
	 * True when a session exists. Starts a connect job when there is none and the last failure is long enough ago:
	 * LoreReconnectIntervalSeconds, or LoreLoginRecheckIntervalSeconds when the failure was a missing login.
	 * Waits for a running job for at most ConnectWaitSeconds, counted per job when the backend is required and over
	 * the whole session otherwise.
	 */
	bool Connect();

	TSharedPtr<ILoreSession> GetSession() const;

	/**
	 * Closes and drops FailedSession if it is still the current session. Only the first failure of the connection is
	 * logged above Verbose, and a failure caused by the shutdown of Lore never is. A failure on an older session leaves
	 * the current one alone.
	 */
	void ReportTransportFailure(const TSharedPtr<ILoreSession>& FailedSession, const FString& Error);

	/** Logs, as a lost connection is logged, what Lore said about a call that left payloads without an answer. The session stays. */
	void ReportItemFailure(const FString& Error);
	ELoreConnectFailure GetLastFailure() const;

	/** Why there is no session, as the last failed attempt gave it; empty when nothing failed. */
	FString GetLastFailureText() const;

	static void ResetNotificationFlagForTesting();

private:
	/** Shared with running jobs, so destroying the connection never waits for a job that is stuck in Lore. */
	struct FState;

	static void StartJob(const TSharedRef<FState>& State, bool bIgnoreRetryInterval);
	static void NotifyLoginNeeded(const TSharedRef<FState>& State, ELoreLoginState Login);
	static void RunJob(const TSharedRef<FState>& State);
	static void Fail(const TSharedRef<FState>& State, ELoreConnectFailure Reason, const FString& Detail);
	static void LogFailure(FState& State, const FString& Line, bool bShuttingDown);

	TSharedRef<FState> State;
};

#if UE_VA_WITH_SLATE
namespace Private
{
/** The notification that asks for a login: it stays up until one of its two buttons, Log in and Dismiss, is used. */
FNotificationInfo MakeLoreLoginNotificationInfo(const FText& Message, TFunction<void()> OnLogInClicked, TFunction<void()> OnDismissed);
}
#endif // UE_VA_WITH_SLATE

} // namespace UE::Virtualization
