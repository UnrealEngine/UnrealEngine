// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"

#include "HAL/Platform.h"
#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Identity/IdentityGetPlayerNicknameByUserIdHelper.h"
#include "Helpers/Identity/IdentityGetPlayerNicknameByLocalUserNumHelper.h"
#include "Helpers/Identity/IdentityNullGettersHelper.h"

#if UE_ENABLE_ICU
#include "Internationalization/BreakIterator.h"
#endif

#define IDENTITY_TAG "[suite_identity]"
#define EG_IDENTITY_GETPLAYERNICKNAME_TAG IDENTITY_TAG "[getplayernickname]"

#define IDENTITY_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, IDENTITY_TAG __VA_ARGS__)

IDENTITY_TEST_CASE("Verify calling Identity GetPlayerNickname by UserId with valid inputs returns the expected result(Success Case)", EG_IDENTITY_GETPLAYERNICKNAME_TAG)
{
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUserId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUserId](FUniqueNetIdPtr InUserId) {LocalUserId = InUserId; })
		.EmplaceStep<FIdentityGetPlayerNicknameByUserIdStep>(&LocalUserId);

	RunToCompletion();
}

IDENTITY_TEST_CASE("Verify calling Identity GetPlayerNickname by LocalUserNum with valid inputs returns the expected result(Success Case)", EG_IDENTITY_GETPLAYERNICKNAME_TAG)
{
	int32 LocalUserNum = 1;
	int32 NumUsersToImplicitLogin = 1;
	
	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetPlayerNicknameByLocalUserNumStep>(LocalUserNum);
	
	RunToCompletion();
}

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP
IDENTITY_TEST_CASE("Verify Identity GetPlayerNickname returns the logged-in user's nickname by LocalUserNum and by UserId on Null(Success Case)", EG_IDENTITY_GETPLAYERNICKNAME_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUserId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FIdentityNullGetPlayerNicknameStep>(LocalUserNum, &LocalUserId);

	RunToCompletion();
}

// Pins current OnlineSubsystemNull behaviour (OnlineIdentityNull.cpp:305 nickname is the id string, OnlineIdentityNull.h:23 display name is fixed); open question for the subsystem owner whether this is intended; update this assertion if it changes. Tracked: UE-421737.
IDENTITY_TEST_CASE("Verify Identity GetPlayerNickname by LocalUserNum and the GetUserAccount display name on Null(Success Case)", EG_IDENTITY_GETPLAYERNICKNAME_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUserId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FIdentityNullGetPlayerNicknameAndDisplayNameStep>(LocalUserNum, &LocalUserId);

	RunToCompletion();
}

IDENTITY_TEST_CASE("Verify Identity GetPlayerNickname by LocalUserNum returns the Null placeholder for a local user with no login on Null(Failure Case)", EG_IDENTITY_GETPLAYERNICKNAME_TAG IDENTITY_NULL_ONLY_TAG)
{
	IDENTITY_NULL_ONLY_GUARD();

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUserId = nullptr;
	int32 NumUsersToImplicitLogin = 1;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUserId](FUniqueNetIdPtr InUserId) { LocalUserId = InUserId; })
		.EmplaceStep<FIdentityNullGetPlayerNicknameNotFoundStep>(MAX_LOCAL_PLAYERS, &LocalUserId);

	RunToCompletion();
}
#endif // PLATFORM_DESKTOP

#if UE_ENABLE_ICU
IDENTITY_TEST_CASE("Verify that player nick name length counting works well", EG_IDENTITY_GETPLAYERNICKNAME_TAG)
{
	REQUIRE(FInternationalization::Get().IsInitialized());

	// Café
	FString StringToCheck(TEXTVIEW("\u0043\u0061\u0066\u0065\u0301"));

	TSharedRef<IBreakIterator> GraphemeBreakIterator = FBreakIterator::CreateCharacterBoundaryIterator();
	GraphemeBreakIterator->SetString(StringToCheck);
	GraphemeBreakIterator->ResetToBeginning();

	int32 Count = 0;
	for (int32 CurrentCharIndex = GraphemeBreakIterator->MoveToNext(); CurrentCharIndex != INDEX_NONE; CurrentCharIndex = GraphemeBreakIterator->MoveToNext())
	{
		Count++;
	}

	// Although there are 5 code points, the number of graphemes is 4
	CHECK(StringToCheck.Len() == 5);
	CHECK(Count == 4);
}
#endif
