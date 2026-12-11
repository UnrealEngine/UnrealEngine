// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Platform.h"
#include "TestDriver.h"
#include "TestUtilities.h"

#include "Online/OnlineSessionNames.h"

#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityCreateUniquePlayerIdFromStringHelper.h"
#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Session/SessionCreateSessionHelper.h"
#include "Helpers/Session/SessionDestroySessionHelper.h"
#include "Helpers/Session/SessionEndSessionHelper.h"
#include "Helpers/Session/SessionFindSessionHelper.h"
#include "Helpers/Session/SessionStartSessionHelper.h"
#include "Helpers/Session/SessionNullStateHelper.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

// Session state and error behaviour as implemented by OnlineSubsystemNull. Other subsystems skip these cases.

#define SESSION_TAG "[suite_session]"
#define EG_SESSION_NULLSTATE_TAG SESSION_TAG "[sessionnullstate]"

#define SESSION_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, SESSION_TAG __VA_ARGS__)

#define SESSION_NULL_ONLY() \
	if (FName(*GetSubsystem()) != NULL_SUBSYSTEM) \
	{ \
		SKIP("Null semantics: session state and error behaviour only verified on OnlineSubsystemNull"); \
	}

namespace SessionNullStateTests
{
	FName MakeSessionName()
	{
		return FName(FString::Printf(TEXT("TestSession_%s"), *FTestUtilities::GetUniqueTestString()));
	}

	FOnlineSessionSettings MakeSessionSettings(int32 PublicConnections, int32 PrivateConnections)
	{
		FOnlineSessionSettings SessionSettings;
		SessionSettings.NumPublicConnections = PublicConnections;
		SessionSettings.NumPrivateConnections = PrivateConnections;
		SessionSettings.Settings.Add(SETTING_GAMEMODE, FOnlineSessionSetting(TEXT("FORTEMPTY"), EOnlineDataAdvertisementType::ViaOnlineService));
		return SessionSettings;
	}
}

SESSION_TEST_CASE("SubsystemNull. Verify calling Session CreateSession with a session name that already exists fails and leaves the existing session unchanged", EG_SESSION_NULLSTATE_TAG)
{
	SESSION_NULL_ONLY();

	int32 LocalUserNum = 0;
	int32 NumUsersToImplicitLogin = 1;
	FName SessionName = SessionNullStateTests::MakeSessionName();
	FOnlineSessionSettings SessionSettings = SessionNullStateTests::MakeSessionSettings(2, 1);

	FOnlineSessionSettings OtherSessionSettings = SessionNullStateTests::MakeSessionSettings(5, 0);
	OtherSessionSettings.bShouldAdvertise = !SessionSettings.bShouldAdvertise;
	OtherSessionSettings.Settings.Add(SETTING_NUMBOTS, FOnlineSessionSetting(3, EOnlineDataAdvertisementType::ViaOnlineService));

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), { SessionName });

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, SessionName, SessionSettings)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::Pending)
		.EmplaceStep<FSessionNullCreateSessionExpectFailStep>(LocalUserNum, SessionName, OtherSessionSettings)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::Pending)
		.EmplaceStep<FSessionDestroySessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(SessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify calling Session StartSession on a session name that doesn't exist or is already started fails", EG_SESSION_NULLSTATE_TAG)
{
	SESSION_NULL_ONLY();

	int32 LocalUserNum = 0;
	int32 NumUsersToImplicitLogin = 1;
	FName SessionName = SessionNullStateTests::MakeSessionName();
	FName MissingSessionName = SessionNullStateTests::MakeSessionName();
	FOnlineSessionSettings SessionSettings = SessionNullStateTests::MakeSessionSettings(1, 0);

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), { SessionName, MissingSessionName });

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FSessionNullStartSessionExpectFailStep>(MissingSessionName)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(MissingSessionName)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, SessionName, SessionSettings)
		.EmplaceStep<FSessionStartSessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::InProgress)
		.EmplaceStep<FSessionNullStartSessionExpectFailStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::InProgress)
		.EmplaceStep<FSessionEndSessionStep>(SessionName)
		.EmplaceStep<FSessionDestroySessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(SessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify calling Session RegisterPlayer on a session name that doesn't exist fails", EG_SESSION_NULLSTATE_TAG)
{
	SESSION_NULL_ONLY();

	int32 NumUsersToImplicitLogin = 1;
	FName MissingSessionName = SessionNullStateTests::MakeSessionName();
	FString FirstPlayer = FString(TEXT("FirstPlayer"));
	FUniqueNetIdPtr Player = nullptr;

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), { MissingSessionName });

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityCreateUniquePlayerIdFromStringStep>(FirstPlayer, [&Player](FUniqueNetIdPtr InUserId) {Player = InUserId; })
		.EmplaceStep<FSessionNullRegisterPlayerExpectFailStep>(MissingSessionName, &Player)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(MissingSessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify calling Session RegisterLocalPlayer on a session name that doesn't exist reports the current Null result", EG_SESSION_NULLSTATE_TAG)
{
	SESSION_NULL_ONLY();

	int32 NumUsersToImplicitLogin = 1;
	FName MissingSessionName = SessionNullStateTests::MakeSessionName();
	FString FirstPlayer = FString(TEXT("FirstPlayer"));
	FUniqueNetIdPtr Player = nullptr;

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), { MissingSessionName });

	// Pins current Null behaviour: FOnlineSessionNull::RegisterLocalPlayer reports Success without a session; open question for the subsystem owner; UE-421737.
	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityCreateUniquePlayerIdFromStringStep>(FirstPlayer, [&Player](FUniqueNetIdPtr InUserId) {Player = InUserId; })
		.EmplaceStep<FSessionNullRegisterLocalPlayerOnMissingSessionStep>(&Player, MissingSessionName)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(MissingSessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify calling Session CancelFindSessions ends the search Failed, and fails without a search in progress", EG_SESSION_NULLSTATE_TAG)
{
	SESSION_NULL_ONLY();

	int32 LocalUserNum = 0;
	int32 NumUsersToImplicitLogin = 1;

	FOnlineSessionSearch SearchSetting;
	SearchSetting.bIsLanQuery = true;
	TSharedRef<FOnlineSessionSearch> SearchSettingRef = MakeShared<FOnlineSessionSearch>(SearchSetting);

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), {}, SearchSettingRef);

	// Pins current Null behaviour: FOnlineSessionNull::CancelFindSessions without a search returns false but its delegate reports true; open question for the subsystem owner; UE-421737.
	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FSessionNullCancelFindSessionsWithoutSearchStep>()
		.EmplaceStep<FSessionNullFindThenCancelStep>(LocalUserNum, SearchSettingRef)
		.EmplaceStep<FSessionNullCheckSearchStep>(SearchSettingRef, EOnlineAsyncTaskState::Failed)
		.EmplaceStep<FSessionNullCancelFindSessionsWithoutSearchStep>();

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify a LAN session keeps its settings and FindSessions completes", EG_SESSION_NULLSTATE_TAG)
{
	SESSION_NULL_ONLY();

	int32 LocalUserNum = 0;
	int32 NumUsersToImplicitLogin = 1;
	int32 NumBots = 3;
	FName SessionName = SessionNullStateTests::MakeSessionName();

	FOnlineSessionSettings SessionSettings = SessionNullStateTests::MakeSessionSettings(2, 0);
	SessionSettings.bIsLANMatch = true;
	SessionSettings.bShouldAdvertise = true;
	SessionSettings.bAllowJoinInProgress = true;
	SessionSettings.Settings.Add(SETTING_NUMBOTS, FOnlineSessionSetting(NumBots, EOnlineDataAdvertisementType::ViaOnlineService));

	FOnlineSessionSearch SearchSetting;
	TSharedRef<FOnlineSessionSearch> SearchSettingRef = MakeShared<FOnlineSessionSearch>(SearchSetting);

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), { SessionName }, SearchSettingRef);

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, SessionName, SessionSettings)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::Pending)
		.EmplaceStep<FSessionFindSessionStep>(LocalUserNum, SearchSettingRef)
		.EmplaceStep<FSessionNullCheckSearchStep>(SearchSettingRef, EOnlineAsyncTaskState::Done)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::Pending)
		.EmplaceStep<FSessionDestroySessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(SessionName);

	RunToCompletion();
}

#endif // PLATFORM_DESKTOP
