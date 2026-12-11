// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"

#include "HAL/Platform.h"
#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Identity/IdentityGetUserPrivilegeHelper.h"
#include "Helpers/Identity/IdentityCreateUniquePlayerIdFromStringHelper.h"
#include "Helpers/Identity/IdentityNullGettersHelper.h"

#define IDENTITY_TAG "[suite_identity]"
#define EG_IDENTITY_GETUSERPRIVILEGE_TAG IDENTITY_TAG "[getuserprivilege]"

#define IDENTITY_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, IDENTITY_TAG __VA_ARGS__)

IDENTITY_TEST_CASE("Verify calling Identity GetUserPrivilege with valid inputs returns the expected result(Success Case)", EG_IDENTITY_GETUSERPRIVILEGE_TAG)
{
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUniqueNetId = nullptr;
	EUserPrivileges::Type PrivilegeType = EUserPrivileges::Type::CanCommunicateOnline;

	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUniqueNetId](FUniqueNetIdPtr InUserId) { LocalUniqueNetId = InUserId; })
		.EmplaceStep<FIdentityGetUserPrivilegeStep>(&LocalUniqueNetId, PrivilegeType);

	RunToCompletion();
}

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP
IDENTITY_TEST_CASE("Verify Identity GetUserPrivilege completes once with no failures for every privilege of the logged-in user on Null(Success Case)", EG_IDENTITY_GETUSERPRIVILEGE_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUniqueNetId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUniqueNetId](FUniqueNetIdPtr InUserId) { LocalUniqueNetId = InUserId; })
		.EmplaceStep<FIdentityNullGetUserPrivilegeStep>(&LocalUniqueNetId);

	RunToCompletion();
}

// Pins current OnlineSubsystemNull behaviour (OnlineIdentityNull.cpp:360: NoFailures for any id); open question for the subsystem owner whether this is intended; update this assertion if it changes. Tracked: UE-421737.
IDENTITY_TEST_CASE("Verify Identity GetUserPrivilege result for an id no local user is logged in with on Null(Failure Case)", EG_IDENTITY_GETUSERPRIVILEGE_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	FUniqueNetIdPtr NotLocalUserId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityCreateUniquePlayerIdFromStringStep>(IDENTITY_NULL_NOT_LOCAL_USER_ID, [&NotLocalUserId](FUniqueNetIdPtr InUserId) { NotLocalUserId = InUserId; })
		.EmplaceStep<FIdentityNullGetUserPrivilegeStep>(&NotLocalUserId);

	RunToCompletion();
}
#endif // PLATFORM_DESKTOP
