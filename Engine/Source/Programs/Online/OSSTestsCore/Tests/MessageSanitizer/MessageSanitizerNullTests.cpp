// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Platform.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

#include "TestDriver.h"

#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/MessageSanitizer/MessageSanitizerNullHelper.h"

// Null-only MessageSanitizer cases. [.NULL] keeps them from being generated for other subsystems,
// and each case also skips at runtime when it is not running on Null.
// The expected values pin current FMessageSanitizerNull behaviour (completes after a ticker delay,
// FMessageSanitizerNull::PerformSanitize replaces "dirty" case-insensitively with "d***y",
// QueryBlockedUser reports every user as not blocked).

#define MESSAGESANITIZER_TAG "[suite_messagesanitizer]"
#define MESSAGESANITIZER_NULL_TAG "[.NULL]"
#define EG_MESSAGESANITIZER_GETMESSAGESANITIZER_TAG MESSAGESANITIZER_TAG "[getmessagesanitizer]" MESSAGESANITIZER_NULL_TAG
#define EG_MESSAGESANITIZER_SANITIZEDISPLAYNAME_TAG MESSAGESANITIZER_TAG "[sanitizedisplayname]" MESSAGESANITIZER_NULL_TAG
#define EG_MESSAGESANITIZER_SANITIZEDISPLAYNAMES_TAG MESSAGESANITIZER_TAG "[sanitizedisplaynames]" MESSAGESANITIZER_NULL_TAG
#define EG_MESSAGESANITIZER_QUERYBLOCKEDUSER_TAG MESSAGESANITIZER_TAG "[queryblockeduser]" MESSAGESANITIZER_NULL_TAG

#define MESSAGESANITIZER_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, MESSAGESANITIZER_TAG __VA_ARGS__)

#define MESSAGESANITIZER_REQUIRE_NULL() \
	if (GetSubsystem() != TEXT("NULL")) \
	{ \
		SKIP("Null-only case: expectations pin FMessageSanitizerNull behaviour"); \
	}

MESSAGESANITIZER_TEST_CASE("SubsystemNull. Verify GetMessageSanitizer returns a valid interface", EG_MESSAGESANITIZER_GETMESSAGESANITIZER_TAG)
{
	MESSAGESANITIZER_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	IMessageSanitizerPtr MessageSanitizer;

	GetPipeline()
		.EmplaceStep<FMessageSanitizerNullGetStep>(LocalUserNum, [&MessageSanitizer](IMessageSanitizerPtr InMessageSanitizer) { MessageSanitizer = InMessageSanitizer; })
		.EmplaceLambda([&MessageSanitizer, LocalUserNum](IOnlineSubsystem* OnlineSubsystem)
			{
				REQUIRE(MessageSanitizer.IsValid());
				// A second call returns the same subsystem-owned instance.
				FString AuthTypeToExclude;
				CHECK(OnlineSubsystem->GetMessageSanitizer(LocalUserNum, AuthTypeToExclude) == MessageSanitizer);
			});

	RunToCompletion();
}

MESSAGESANITIZER_TEST_CASE("SubsystemNull. Verify SanitizeDisplayName returns a clean string unchanged", EG_MESSAGESANITIZER_SANITIZEDISPLAYNAME_TAG)
{
	MESSAGESANITIZER_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const FString CleanName = TEXT("MessageSanitizerNullTests CleanName");

	GetPipeline()
		.EmplaceStep<FMessageSanitizerNullSanitizeDisplayNameStep>(LocalUserNum, CleanName, [&CleanName](bool bSuccess, const FString& SanitizedMessage)
			{
				CHECK(bSuccess);
				CHECK(SanitizedMessage.Equals(CleanName, ESearchCase::CaseSensitive));
			});

	RunToCompletion();
}

MESSAGESANITIZER_TEST_CASE("SubsystemNull. Verify SanitizeDisplayName masks the Null test word", EG_MESSAGESANITIZER_SANITIZEDISPLAYNAME_TAG)
{
	MESSAGESANITIZER_REQUIRE_NULL();

	const int32 LocalUserNum = 0;

	// Pins current FMessageSanitizerNull::PerformSanitize behaviour: "dirty" -> "d***y".
	GetPipeline()
		.EmplaceStep<FMessageSanitizerNullSanitizeDisplayNameStep>(LocalUserNum, TEXT("my dirty name"), [](bool bSuccess, const FString& SanitizedMessage)
			{
				CHECK(bSuccess);
				CHECK(SanitizedMessage.Equals(TEXT("my d***y name"), ESearchCase::CaseSensitive));
			});

	RunToCompletion();
}

MESSAGESANITIZER_TEST_CASE("SubsystemNull. Verify SanitizeDisplayName masks every occurrence of the Null test word regardless of case", EG_MESSAGESANITIZER_SANITIZEDISPLAYNAME_TAG)
{
	MESSAGESANITIZER_REQUIRE_NULL();

	const int32 LocalUserNum = 0;

	// Pins current FMessageSanitizerNull::PerformSanitize behaviour: FString::Replace is case-insensitive
	// and replaces every occurrence, always with the lower-case mask.
	GetPipeline()
		.EmplaceStep<FMessageSanitizerNullSanitizeDisplayNameStep>(LocalUserNum, TEXT("Dirty and DIRTY and dirty"), [](bool bSuccess, const FString& SanitizedMessage)
			{
				CHECK(bSuccess);
				CHECK(SanitizedMessage.Equals(TEXT("d***y and d***y and d***y"), ESearchCase::CaseSensitive));
			});

	RunToCompletion();
}

MESSAGESANITIZER_TEST_CASE("SubsystemNull. Verify SanitizeDisplayNames returns one result per input in input order", EG_MESSAGESANITIZER_SANITIZEDISPLAYNAMES_TAG)
{
	MESSAGESANITIZER_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const TArray<FString> DisplayNames = { TEXT("first clean"), TEXT("second dirty"), TEXT(""), TEXT("dirty fourth"), TEXT("fifth clean") };
	const TArray<FString> ExpectedNames = { TEXT("first clean"), TEXT("second d***y"), TEXT(""), TEXT("d***y fourth"), TEXT("fifth clean") };

	GetPipeline()
		.EmplaceStep<FMessageSanitizerNullSanitizeDisplayNamesStep>(LocalUserNum, DisplayNames, [&ExpectedNames](bool bSuccess, const TArray<FString>& SanitizedMessages)
			{
				CHECK(bSuccess);
				REQUIRE(SanitizedMessages.Num() == ExpectedNames.Num());
				for (int32 Index = 0; Index < ExpectedNames.Num(); ++Index)
				{
					CAPTURE(Index);
					CHECK(SanitizedMessages[Index].Equals(ExpectedNames[Index], ESearchCase::CaseSensitive));
				}
			});

	RunToCompletion();
}

MESSAGESANITIZER_TEST_CASE("SubsystemNull. Verify SanitizeDisplayNames with no inputs succeeds with no results", EG_MESSAGESANITIZER_SANITIZEDISPLAYNAMES_TAG)
{
	MESSAGESANITIZER_REQUIRE_NULL();

	const int32 LocalUserNum = 0;

	GetPipeline()
		.EmplaceStep<FMessageSanitizerNullSanitizeDisplayNamesStep>(LocalUserNum, TArray<FString>(), [](bool bSuccess, const TArray<FString>& SanitizedMessages)
			{
				CHECK(bSuccess);
				CHECK(SanitizedMessages.Num() == 0);
			})
		// Positive control: the same call with one input returns one result.
		.EmplaceStep<FMessageSanitizerNullSanitizeDisplayNamesStep>(LocalUserNum, TArray<FString>{ TEXT("control dirty") }, [](bool bSuccess, const TArray<FString>& SanitizedMessages)
			{
				CHECK(bSuccess);
				REQUIRE(SanitizedMessages.Num() == 1);
				CHECK(SanitizedMessages[0].Equals(TEXT("control d***y"), ESearchCase::CaseSensitive));
			});

	RunToCompletion();
}

MESSAGESANITIZER_TEST_CASE("SubsystemNull. Verify QueryBlockedUser returns the queried user id and not blocked", EG_MESSAGESANITIZER_QUERYBLOCKEDUSER_TAG)
{
	MESSAGESANITIZER_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const FString FirstUserId = TEXT("MessageSanitizerNullTests_QueryBlockedUser_A");
	const FString SecondUserId = TEXT("MessageSanitizerNullTests_QueryBlockedUser_B");
	const FString FromPlatform = TEXT("");

	// Pins current FMessageSanitizerNull::QueryBlockedUser behaviour: echoes the id and reports not blocked.
	// Two distinct ids show the result belongs to the query that produced it.
	GetPipeline()
		.EmplaceStep<FMessageSanitizerNullQueryBlockedUserStep>(LocalUserNum, FirstUserId, FromPlatform, [&FirstUserId](const FBlockedQueryResult& QueryResult)
			{
				CHECK(QueryResult.UserId.Equals(FirstUserId, ESearchCase::CaseSensitive));
				CHECK(QueryResult.bIsBlocked == false);
				CHECK(QueryResult.bIsBlockedNonFriends == false);
			})
		.EmplaceStep<FMessageSanitizerNullQueryBlockedUserStep>(LocalUserNum, SecondUserId, FromPlatform, [&SecondUserId](const FBlockedQueryResult& QueryResult)
			{
				CHECK(QueryResult.UserId.Equals(SecondUserId, ESearchCase::CaseSensitive));
				CHECK(QueryResult.bIsBlocked == false);
				CHECK(QueryResult.bIsBlockedNonFriends == false);
			});

	RunToCompletion();
}

#endif // PLATFORM_DESKTOP
