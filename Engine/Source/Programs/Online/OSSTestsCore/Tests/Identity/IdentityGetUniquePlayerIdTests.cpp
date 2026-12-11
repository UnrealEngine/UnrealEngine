// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"

#include "HAL/Platform.h"
#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Identity/IdentityLoginHelper.h"
#include "Helpers/Identity/IdentityLogoutHelper.h"
#include "Helpers/Identity/IdentityNullGettersHelper.h"

#define IDENTITY_TAG "[suite_identity]"
#define EG_IDENTITY_GETUNIQUEPLAYERID_TAG IDENTITY_TAG "[getuniqueplayerid]"

#define IDENTITY_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, IDENTITY_TAG __VA_ARGS__)

IDENTITY_TEST_CASE("Verify calling Identity GetUniquePlayerId with valid inputs returns the expected result(Success Case)", EG_IDENTITY_GETUNIQUEPLAYERID_TAG)
{
	int32 LocalUserNum = 0;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum);

	RunToCompletion();
}

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP
IDENTITY_TEST_CASE("Verify Identity GetUniquePlayerId returns the valid id the login reported on Null(Success Case)", EG_IDENTITY_GETUNIQUEPLAYERID_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LoginUserId = nullptr;

	// Log in explicitly (no implicit login) so the id the login completion reports can be compared with the getter.
	TArray<FOnlineAccountCredentials> Credentials = GetCredentials(0, 1);
	REQUIRE(Credentials.Num() >= 1);

	GetPipeline()
		.EmplaceStep<FIdentityNullLoginStep>(LocalUserNum, Credentials[0], &LoginUserId)
		.EmplaceStep<FIdentityNullGetUniquePlayerIdStep>(LocalUserNum, &LoginUserId)
		.EmplaceStep<FIdentityLogoutStep>(LocalUserNum);

	RunToCompletion();
}

IDENTITY_TEST_CASE("Verify Identity GetUniquePlayerId returns nullptr for a local user with no login on Null(Failure Case)", EG_IDENTITY_GETUNIQUEPLAYERID_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityNullGetUniquePlayerIdNotFoundStep>(MAX_LOCAL_PLAYERS)
		.EmplaceStep<FIdentityNullGetUniquePlayerIdNotFoundStep>(-1)
		.EmplaceStep<FIdentityNullGetUniquePlayerIdNotFoundStep>(1); // in range, but only local user 0 is logged in

	RunToCompletion();
}
#endif // PLATFORM_DESKTOP
