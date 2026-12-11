// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"
#include "TestUtilities.h"

#include "Online/OnlineSessionNames.h"

#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Session/SessionCreateSessionHelper.h"
#include "Helpers/Session/SessionEndSessionHelper.h"
#include "Helpers/Session/SessionDestroySessionHelper.h"
#include "Helpers/Session/SessionStartSessionHelper.h"
#include "Helpers/Session/SessionNullStateHelper.h"

#define SESSION_TAG "[suite_session]"
#define EG_SESSION_STARTSESSION_TAG SESSION_TAG "[startsession]"

#define SESSION_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, SESSION_TAG __VA_ARGS__)

SESSION_TEST_CASE("Verify calling Session StartSession with valid inputs returns the expected result(Success Case)", EG_SESSION_STARTSESSION_TAG)
{
	int32 LocalUserNum = 0;
	int32 PublicConnections = 1;
	int32 NumUsersToImplicitLogin = 1;
	FUniqueNetIdPtr UserId = nullptr;
	FName SessionName = FName(FString::Printf(TEXT("TestSession_%s"), *FTestUtilities::GetUniqueTestString()));
	FOnlineSessionSetting GamemodeSetting(TEXT("FORTEMPTY"), EOnlineDataAdvertisementType::ViaOnlineService);

	FOnlineSessionSettings SessionSettings;
	SessionSettings.NumPublicConnections = PublicConnections;
	SessionSettings.Settings.Add(SETTING_GAMEMODE, GamemodeSetting);

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), { SessionName });

	// The FSessionNullCheck* steps assert only on Null and pass through on other subsystems.
	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&UserId](FUniqueNetIdPtr InUserId) {UserId = InUserId; })
		.EmplaceStep<FSessionCreateSessionStep>(&UserId, SessionName, SessionSettings)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::Pending)
		.EmplaceStep<FSessionStartSessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::InProgress)
		.EmplaceStep<FSessionEndSessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::Ended)
		.EmplaceStep<FSessionDestroySessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(SessionName);

	RunToCompletion();
}