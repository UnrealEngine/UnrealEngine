// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"

#include "HAL/Platform.h"
#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Identity/IdentityGetPlatformUserIdFromUniqueNetIdHelper.h"
#include "Helpers/Identity/IdentityNullGettersHelper.h"

#define IDENTITY_TAG "[suite_identity]"
#define EG_IDENTITY_GETPLATFORMUSERID_TAG IDENTITY_TAG "[getplatformuserid]"

#define IDENTITY_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, IDENTITY_TAG __VA_ARGS__)

IDENTITY_TEST_CASE("Verify calling Identity GetPlatformUserId from UniqueNetId with valid inputs returns the expected result(Success Case)", EG_IDENTITY_GETPLATFORMUSERID_TAG)
{
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUniqueNetId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUniqueNetId](FUniqueNetIdPtr InUserId) { LocalUniqueNetId = InUserId; })
		.EmplaceStep<FIdentityGetPlatformUserIdFromUniqueNetIdStep>(&LocalUniqueNetId);

	RunToCompletion();
}

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP
IDENTITY_TEST_CASE("Verify Identity GetPlatformUserId from UniqueNetId maps the logged-in id back to its local user's platform user on Null(Success Case)", EG_IDENTITY_GETPLATFORMUSERID_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUniqueNetId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUniqueNetId](FUniqueNetIdPtr InUserId) { LocalUniqueNetId = InUserId; })
		.EmplaceStep<FIdentityNullGetPlatformUserIdStep>(LocalUserNum, &LocalUniqueNetId);

	RunToCompletion();
}

IDENTITY_TEST_CASE("Verify Identity GetPlatformUserId from UniqueNetId returns none for an id no local user is logged in with on Null(Failure Case)", EG_IDENTITY_GETPLATFORMUSERID_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityNullGetPlatformUserIdNotLocalStep>();

	RunToCompletion();
}
#endif // PLATFORM_DESKTOP
