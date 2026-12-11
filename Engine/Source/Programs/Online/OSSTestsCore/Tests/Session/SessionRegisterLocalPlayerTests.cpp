// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"
#include "TestUtilities.h"

#include "Online/OnlineSessionNames.h"

#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityCreateUniquePlayerIdFromStringHelper.h"
#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Session/SessionCreateSessionHelper.h"
#include "Helpers/Session/SessionDestroySessionHelper.h"
#include "Helpers/Session/SessionRegisterLocalPlayerHelper.h"
#include "Helpers/Session/SessionUnregisterLocalPlayerHelper.h"
#include "Helpers/Session/SessionIsPlayerInSessionHelper.h"
#include "Helpers/Session/SessionNullStateHelper.h"

#define SESSION_TAG "[suite_session]"
#define EG_SESSION_REGISTERLOCALPLAYERSSTEP_TAG SESSION_TAG "[registerlocalplayer]"

#define SESSION_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, SESSION_TAG __VA_ARGS__)

SESSION_TEST_CASE("Verify calling Session RegisterLocalPlayer with valid inputs returns the expected result(Success Case)", EG_SESSION_REGISTERLOCALPLAYERSSTEP_TAG)
{
	int32 LocalUserNum = 0;
	int32 PublicConnections = 1;
	int32 PrivateConnections = 1;
	int32 NumUsersToImplicitLogin = 1;
	FUniqueNetIdPtr UserId = nullptr;
	FName SessionName = FName(FString::Printf(TEXT("TestSession_%s"), *FTestUtilities::GetUniqueTestString()));
	FOnlineSessionSetting GamemodeSetting(TEXT("FORTEMPTY"), EOnlineDataAdvertisementType::ViaOnlineService);

	FOnlineSessionSettings SessionSettings;
	SessionSettings.NumPublicConnections = PublicConnections;
	SessionSettings.NumPrivateConnections = PrivateConnections;
	SessionSettings.Settings.Add(SETTING_GAMEMODE, GamemodeSetting);

	FString FirstPlayer = FString(TEXT("FirstPlayer"));
	FUniqueNetIdPtr Player = nullptr;

	EOnJoinSessionCompleteResult::Type ExpectedSuccessType = EOnJoinSessionCompleteResult::Type::Success;

	FSessionNullCleanupGuard NullCleanup(GetSubsystemPtr(), { SessionName });

	// The FSessionNullCheck* steps assert only on Null and pass through on other subsystems.
	// Pins current Null behaviour: FOnlineSessionNull::RegisterLocalPlayer only reports Success and leaves RegisteredPlayers empty; open question for the subsystem owner; UE-421737.
	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&UserId](FUniqueNetIdPtr InUserId) {UserId = InUserId; })
		.EmplaceStep<FSessionCreateSessionStep>(&UserId, SessionName, SessionSettings)
		.EmplaceStep<FSessionNullCheckNamedSessionStep>(SessionName, SessionSettings, EOnlineSessionState::Pending)
		.EmplaceStep<FIdentityCreateUniquePlayerIdFromStringStep>(FirstPlayer, [&Player](FUniqueNetIdPtr InUserId) {Player = InUserId; })
		.EmplaceStep<FSessionRegisterLocalPlayerStep>(&Player, SessionName, ExpectedSuccessType)
		.EmplaceStep<FSessionNullCheckRegisteredPlayersStep>(SessionName, PublicConnections, PrivateConnections)
		.EmplaceStep<FSessionUnregisterLocalPlayerStep>(&Player, SessionName)
		.EmplaceStep<FSessionNullCheckRegisteredPlayersStep>(SessionName, PublicConnections, PrivateConnections)
		.EmplaceStep<FSessionDestroySessionStep>(SessionName)
		.EmplaceStep<FSessionNullCheckNoSessionStep>(SessionName);

	RunToCompletion();
}