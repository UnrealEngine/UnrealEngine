// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"

#include "HAL/Platform.h"
#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityGetAuthTypeHelper.h"
#include "Helpers/Identity/IdentityLoginHelper.h"
#include "Helpers/Identity/IdentityLogoutHelper.h"
#include "Helpers/Identity/IdentityNullGettersHelper.h"

#define IDENTITY_TAG "[suite_identity]"
#define EG_IDENTITY_GETAUTHTYPE_TAG IDENTITY_TAG "[getauthtype]"

#define IDENTITY_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, IDENTITY_TAG __VA_ARGS__)

IDENTITY_TEST_CASE("Verify calling Identity GetAuthType with valid inputs returns the expected result(Success Case)", IDENTITY_TAG)
{
	int32 LocalUserNum = 0;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetAuthTypeStep>();

	RunToCompletion();
}

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP
IDENTITY_TEST_CASE("Verify Identity GetAuthType returns the Null auth type before and after login on Null(Success Case)", EG_IDENTITY_GETAUTHTYPE_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 LocalUserNum = 0;

	// Log in explicitly (no implicit login) so GetAuthType is also checked with no user logged in.
	TArray<FOnlineAccountCredentials> Credentials = GetCredentials(0, 1);
	REQUIRE(Credentials.Num() >= 1);

	GetPipeline()
		.EmplaceStep<FIdentityNullGetAuthTypeStep>()
		.EmplaceStep<FIdentityLoginStep>(LocalUserNum, Credentials[0])
		.EmplaceStep<FIdentityNullGetAuthTypeStep>()
		.EmplaceStep<FIdentityLogoutStep>(LocalUserNum);

	RunToCompletion();
}
#endif // PLATFORM_DESKTOP
