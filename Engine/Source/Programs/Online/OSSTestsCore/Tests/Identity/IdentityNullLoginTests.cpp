// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Null-only OSSv1 Identity login lifecycle cases: what Login, Logout, AutoLogin, GetAuthToken and RevokeAuthToken
// leave behind on the Null subsystem. The values asserted here are the ones FOnlineIdentityNull produces, so these
// cases only register for the Null subsystem: the [.Null] tag keeps them off other subsystems, and the file is
// desktop-only because some non-desktop OSSTests configs also run the Null subsystem.

#include "CoreMinimal.h"

#if PLATFORM_DESKTOP

#include "TestDriver.h"

#include "OnlineSubsystemCatchHelper.h"
#include "Helpers/Identity/IdentityNullLoginHelper.h"

#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"

#define IDENTITY_TAG "[suite_identity]"
#define EG_IDENTITY_NULLLOGIN_TAG IDENTITY_TAG "[nulllogin][.Null]"

#define IDENTITY_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, IDENTITY_TAG __VA_ARGS__)

static_assert(MAX_LOCAL_PLAYERS > 1, "The never-logged-in case needs a second local user slot");

namespace IdentityNullLoginTests
{
	// Local user that no other OSSTests case logs in, for the never-logged-in Logout case.
	constexpr int32 UnusedLocalUserNum = MAX_LOCAL_PLAYERS - 1;
	// Value of FUserOnlineAccountNull::GetAccessToken, which FOnlineIdentityNull::GetAuthToken returns while logged in.
	const TCHAR* const NullAuthToken = TEXT("DummyAuthTicket");

	FString MakeAutoLoginCommandLine(const FOnlineAccountCredentials& Credentials, bool bIncludePassword)
	{
		FString CommandLine = TEXT("AUTH_TYPE=") + Credentials.Type + TEXT(",AUTH_LOGIN=") + Credentials.Id;
		if (bIncludePassword)
		{
			CommandLine += TEXT(",AUTH_PASSWORD=") + Credentials.Token;
		}
		return CommandLine;
	}
}

IDENTITY_TEST_CASE("Null: Verify Identity Login fires OnLoginComplete once with the id GetUniquePlayerId returns and sets LoggedIn", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(LocalUserNum, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	TSharedRef<FIdentityNullLoginRecord> LoginRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Login, LocalUserNum, LocalUserNum, true, LoginRecord, AccountCreds[0])
		.EmplaceLambda([LocalUserNum, LoginRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
				CHECK(LoginRecord->bReturnValue);
				CHECK(LoginRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(LoginRecord->bCompleteWasSuccessful);
				CHECK(LoginRecord->CompleteError.IsEmpty());
				REQUIRE(LoginRecord->CompleteUserId.IsValid());
				CHECK(LoginRecord->CompleteUserId->IsValid());

				FUniqueNetIdPtr PlayerId = Identity->GetUniquePlayerId(LocalUserNum);
				REQUIRE(PlayerId.IsValid());
				CHECK(*PlayerId == *LoginRecord->CompleteUserId);

				CHECK(Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn);
				CHECK(Identity->GetLoginStatus(*LoginRecord->CompleteUserId) == ELoginStatus::LoggedIn);

				// Pins current FOnlineIdentityNull::Login behaviour: it does not trigger OnLoginStatusChanged on NotLoggedIn -> LoggedIn; open question for the subsystem owner.
				CHECK(LoginRecord->StatusChanges.Num() == 0);
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LogoutRecord](IOnlineSubsystem*)
			{
				CHECK(LogoutRecord->bReturnValue);
				CHECK(LogoutRecord->bCompleteWasSuccessful);
			});

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity Logout fires OnLogoutComplete once with success and sets NotLoggedIn", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(LocalUserNum, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	TSharedRef<FIdentityNullLoginRecord> LoginRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Login, LocalUserNum, LocalUserNum, true, LoginRecord, AccountCreds[0])
		.EmplaceLambda([LocalUserNum, LoginRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				// Positive control: the user is logged in before Logout.
				CHECK(LoginRecord->bCompleteWasSuccessful);
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn);
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LocalUserNum, LoginRecord, LogoutRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
				CHECK(LogoutRecord->bReturnValue);
				CHECK(LogoutRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(LogoutRecord->bCompleteWasSuccessful);

				CHECK(Identity->GetUniquePlayerId(LocalUserNum) == nullptr);
				CHECK(Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::NotLoggedIn);
				REQUIRE(LoginRecord->CompleteUserId.IsValid());
				CHECK(Identity->GetLoginStatus(*LoginRecord->CompleteUserId) == ELoginStatus::NotLoggedIn);

				// Pins current FOnlineIdentityNull::Logout behaviour: it does not trigger OnLoginStatusChanged on LoggedIn -> NotLoggedIn; open question for the subsystem owner.
				CHECK(LogoutRecord->StatusChanges.Num() == 0);
			});

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity GetAuthToken is the Null token while logged in and empty after Logout", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(LocalUserNum, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	TSharedRef<FIdentityNullLoginRecord> LoginRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceLambda([LocalUserNum](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetAuthToken(LocalUserNum).IsEmpty());
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Login, LocalUserNum, LocalUserNum, true, LoginRecord, AccountCreds[0])
		.EmplaceLambda([LocalUserNum, LoginRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(LoginRecord->bCompleteWasSuccessful);
				CHECK(LoginRecord->CompleteLocalUserNum == LocalUserNum);
				// Pins current FOnlineIdentityNull::GetAuthToken behaviour: the fixed FUserOnlineAccountNull::GetAccessToken value.
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetAuthToken(LocalUserNum) == FString(IdentityNullLoginTests::NullAuthToken));
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LocalUserNum, LogoutRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(LogoutRecord->bCompleteWasSuccessful);
				// FOnlineIdentityNull::GetAuthToken returns an empty string once the user has no id.
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetAuthToken(LocalUserNum).IsEmpty());
			});

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity AutoLogin with AUTH_TYPE, AUTH_LOGIN and AUTH_PASSWORD on the command line logs the user in", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(LocalUserNum, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	const FString SavedCommandLine = FCommandLine::Get();
	ON_SCOPE_EXIT{ FCommandLine::Set(*SavedCommandLine); };
	const FString AutoLoginCommandLine = IdentityNullLoginTests::MakeAutoLoginCommandLine(AccountCreds[0], true);

	TSharedRef<FIdentityNullLoginRecord> LoginRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceLambda([AutoLoginCommandLine](IOnlineSubsystem*) { FCommandLine::Set(*AutoLoginCommandLine); })
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::AutoLogin, LocalUserNum, LocalUserNum, true, LoginRecord)
		.EmplaceLambda([LocalUserNum, LoginRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
				CHECK(LoginRecord->bReturnValue);
				CHECK(LoginRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(LoginRecord->bCompleteWasSuccessful);
				REQUIRE(LoginRecord->CompleteUserId.IsValid());
				FUniqueNetIdPtr PlayerId = Identity->GetUniquePlayerId(LocalUserNum);
				REQUIRE(PlayerId.IsValid());
				CHECK(*PlayerId == *LoginRecord->CompleteUserId);
				CHECK(Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn);
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LogoutRecord](IOnlineSubsystem*) { CHECK(LogoutRecord->bCompleteWasSuccessful); });

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity AutoLogin with no AUTH_ values on the command line logs the user in with empty credentials", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;

	const FString SavedCommandLine = FCommandLine::Get();
	ON_SCOPE_EXIT{ FCommandLine::Set(*SavedCommandLine); };

	TSharedRef<FIdentityNullLoginRecord> LoginRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceLambda([](IOnlineSubsystem*) { FCommandLine::Set(TEXT("-NullLoginTestsNoAuth")); })
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::AutoLogin, LocalUserNum, LocalUserNum, true, LoginRecord)
		.EmplaceLambda([LocalUserNum, LoginRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
				// Pins current FOnlineIdentityNull::AutoLogin behaviour with bRequireLoginCredentials=false (the BaseEngine.ini default):
				// with no AUTH_LOGIN it calls Login with empty credentials, which succeeds.
				CHECK(LoginRecord->bReturnValue);
				CHECK(LoginRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(LoginRecord->bCompleteWasSuccessful);
				REQUIRE(LoginRecord->CompleteUserId.IsValid());
				FUniqueNetIdPtr PlayerId = Identity->GetUniquePlayerId(LocalUserNum);
				REQUIRE(PlayerId.IsValid());
				CHECK(*PlayerId == *LoginRecord->CompleteUserId);
				CHECK(Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn);
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LogoutRecord](IOnlineSubsystem*) { CHECK(LogoutRecord->bCompleteWasSuccessful); });

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity AutoLogin with AUTH_LOGIN but no AUTH_PASSWORD fails without a delegate, and succeeds once the password is added", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(LocalUserNum, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	const FString SavedCommandLine = FCommandLine::Get();
	ON_SCOPE_EXIT{ FCommandLine::Set(*SavedCommandLine); };
	const FString NoPasswordCommandLine = IdentityNullLoginTests::MakeAutoLoginCommandLine(AccountCreds[0], false);
	const FString FullCommandLine = IdentityNullLoginTests::MakeAutoLoginCommandLine(AccountCreds[0], true);

	TSharedRef<FIdentityNullLoginRecord> FailedRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> ControlRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceLambda([NoPasswordCommandLine](IOnlineSubsystem*) { FCommandLine::Set(*NoPasswordCommandLine); })
		// Pins current FOnlineIdentityNull::AutoLogin behaviour: with AUTH_LOGIN but no AUTH_PASSWORD it returns false without calling Login, so no OnLoginComplete fires.
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::AutoLogin, LocalUserNum, LocalUserNum, false, FailedRecord)
		.EmplaceLambda([LocalUserNum, FailedRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
				CHECK(FailedRecord->bCalled);
				CHECK_FALSE(FailedRecord->bReturnValue);
				CHECK(FailedRecord->StatusChanges.Num() == 0);
				CHECK(Identity->GetUniquePlayerId(LocalUserNum) == nullptr);
				CHECK(Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::NotLoggedIn);
			})
		// Positive control: the same credentials with AUTH_PASSWORD log the user in.
		.EmplaceLambda([FullCommandLine](IOnlineSubsystem*) { FCommandLine::Set(*FullCommandLine); })
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::AutoLogin, LocalUserNum, LocalUserNum, true, ControlRecord)
		.EmplaceLambda([LocalUserNum, ControlRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(ControlRecord->bReturnValue);
				CHECK(ControlRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(ControlRecord->bCompleteWasSuccessful);
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn);
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LogoutRecord](IOnlineSubsystem*) { CHECK(LogoutRecord->bCompleteWasSuccessful); });

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity RevokeAuthToken completes once with a not-implemented error and leaves the user logged in", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(LocalUserNum, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	TSharedRef<FIdentityNullLoginRecord> LoginRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullRevokeAuthTokenRecord> RevokeRecord = MakeShared<FIdentityNullRevokeAuthTokenRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Login, LocalUserNum, LocalUserNum, true, LoginRecord, AccountCreds[0])
		.EmplaceLambda([LocalUserNum, LoginRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				// Positive control: logged in with the Null token before the revoke.
				CHECK(LoginRecord->bCompleteWasSuccessful);
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetAuthToken(LocalUserNum) == FString(IdentityNullLoginTests::NullAuthToken));
			})
		.EmplaceStep<FIdentityNullRevokeAuthTokenStep>(LoginRecord, RevokeRecord)
		.EmplaceLambda([LocalUserNum, LoginRecord, RevokeRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
				REQUIRE(RevokeRecord->UserId.IsValid());
				REQUIRE(LoginRecord->CompleteUserId.IsValid());
				CHECK(*RevokeRecord->UserId == *LoginRecord->CompleteUserId);
				// Pins current FOnlineIdentityNull::RevokeAuthToken behaviour: not implemented, completes on the next tick with a failed FOnlineError; open question for the subsystem owner.
				CHECK_FALSE(RevokeRecord->Error.WasSuccessful());
				CHECK(RevokeRecord->Error.GetErrorCode() == FString(TEXT("RevokeAuthToken not implemented")));
				// Nothing is revoked: the user stays logged in with the same token.
				CHECK(Identity->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn);
				CHECK(Identity->GetAuthToken(LocalUserNum) == FString(IdentityNullLoginTests::NullAuthToken));
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LogoutRecord](IOnlineSubsystem*) { CHECK(LogoutRecord->bCompleteWasSuccessful); });

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity Logout for a local user that never logged in fails, and Login then Logout for that user succeeds", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = IdentityNullLoginTests::UnusedLocalUserNum;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(0, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	TSharedRef<FIdentityNullLoginRecord> FailedLogoutRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LoginRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		// The reset logs out local user 0 too: unless bAddUserNumToNullId is set, FOnlineIdentityNull::GenerateRandomUserId can give both users the same id, and so one shared cached account.
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, FailedLogoutRecord)
		.EmplaceLambda([LocalUserNum, FailedLogoutRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				// Pins current FOnlineIdentityNull::Logout behaviour for a user with no id: returns false and fires OnLogoutComplete once with failure.
				CHECK_FALSE(FailedLogoutRecord->bReturnValue);
				CHECK(FailedLogoutRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK_FALSE(FailedLogoutRecord->bCompleteWasSuccessful);
				CHECK(FailedLogoutRecord->StatusChanges.Num() == 0);
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetLoginStatus(LocalUserNum) == ELoginStatus::NotLoggedIn);
			})
		// Positive control: the same local user can log in and out.
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Login, LocalUserNum, LocalUserNum, true, LoginRecord, AccountCreds[0])
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LocalUserNum, LoginRecord, LogoutRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(LoginRecord->bReturnValue);
				CHECK(LoginRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(LoginRecord->bCompleteWasSuccessful);
				CHECK(LogoutRecord->bReturnValue);
				CHECK(LogoutRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(LogoutRecord->bCompleteWasSuccessful);
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetLoginStatus(LocalUserNum) == ELoginStatus::NotLoggedIn);
			});

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

IDENTITY_TEST_CASE("Null: Verify Identity Login with an out-of-range local user number fails, and Login for local user 0 succeeds", EG_IDENTITY_NULLLOGIN_TAG)
{
	REQUIRE(GetSubsystem() == FString(TEXT("Null")));
	int32 LocalUserNum = 0;
	int32 OutOfRangeLocalUserNum = MAX_LOCAL_PLAYERS;
	TArray<FOnlineAccountCredentials> AccountCreds = GetCredentials(LocalUserNum, 1);
	REQUIRE(AccountCreds.Num() >= 1);

	TSharedRef<FIdentityNullLoginRecord> FailedRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> ControlRecord = MakeShared<FIdentityNullLoginRecord>();
	TSharedRef<FIdentityNullLoginRecord> LogoutRecord = MakeShared<FIdentityNullLoginRecord>();

	FTestDriver LocalDriver;
	FTestPipeline LocalPipeline = LocalDriver.MakePipeline()
		.EmplaceStep<FIdentityNullEnsureAllLoggedOutStep>()
		// Delegates cannot be bound for an out-of-range user, so listen on local user 0 to check the failed call does not complete there.
		// Pins current FOnlineIdentityNull::Login behaviour: returns false; its failure completion is dropped because the per-user delegate trigger ignores out-of-range users.
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Login, OutOfRangeLocalUserNum, LocalUserNum, false, FailedRecord, AccountCreds[0])
		.EmplaceLambda([LocalUserNum, OutOfRangeLocalUserNum, FailedRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
				CHECK(FailedRecord->bCalled);
				CHECK_FALSE(FailedRecord->bReturnValue);
				CHECK(FailedRecord->StatusChanges.Num() == 0);
				CHECK(Identity->GetUniquePlayerId(OutOfRangeLocalUserNum) == nullptr);
				CHECK(Identity->GetLoginStatus(OutOfRangeLocalUserNum) == ELoginStatus::NotLoggedIn);
				CHECK(Identity->GetUniquePlayerId(LocalUserNum) == nullptr);
			})
		// Positive control: the same credentials log in local user 0.
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Login, LocalUserNum, LocalUserNum, true, ControlRecord, AccountCreds[0])
		.EmplaceLambda([LocalUserNum, ControlRecord](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(ControlRecord->bReturnValue);
				CHECK(ControlRecord->CompleteLocalUserNum == LocalUserNum);
				CHECK(ControlRecord->bCompleteWasSuccessful);
				CHECK(OnlineSubsystem->GetIdentityInterface()->GetLoginStatus(LocalUserNum) == ELoginStatus::LoggedIn);
			})
		.EmplaceStep<FIdentityNullLoginOpStep>(EIdentityNullLoginOp::Logout, LocalUserNum, LocalUserNum, true, LogoutRecord)
		.EmplaceLambda([LogoutRecord](IOnlineSubsystem*) { CHECK(LogoutRecord->bCompleteWasSuccessful); });

	REQUIRE(LocalDriver.AddPipeline(MoveTemp(LocalPipeline), GetSubsystem()));
	LocalDriver.RunToCompletion();
}

#endif // PLATFORM_DESKTOP
