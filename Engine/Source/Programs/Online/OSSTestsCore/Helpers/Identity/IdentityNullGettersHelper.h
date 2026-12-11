// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineIdentityInterface.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemNames.h"

/*
 * Steps for the Identity getter cases whose expectations hold only for the Null subsystem: the values Null generates and
 * Null's behaviour for users it does not know. Shared helpers keep their service-agnostic checks; these steps are used only
 * by cases tagged IDENTITY_NULL_ONLY_TAG whose body starts with IDENTITY_NULL_ONLY_GUARD().
 */

// Exclusive-service tag (same mechanism as the [.EOS] Login cases): the case is registered only for the Null subsystem
// while Null is in the configured services list. The fixture strips every '.' from a case's tags on that service, so
// these cases must not also carry [.] (it would become an empty tag).
#define IDENTITY_NULL_ONLY_TAG "[.Null]"

// Configs whose services list has no Null still register [.Null] cases (hidden, but a matching tag filter selects them):
// skip there rather than assert Null values against another subsystem.
#define IDENTITY_NULL_ONLY_GUARD() \
	if (FName(*GetSubsystem()) != NULL_SUBSYSTEM) \
	{ \
		SKIP("Null-only expectations"); \
	}

// A string id no local user is logged in with (Null ids are "<host>-<guid or login id>").
#define IDENTITY_NULL_NOT_LOCAL_USER_ID TEXT("osstests-not-a-local-user")

/*
 * Logs LocalUserNum in and saves the user id the login completion delegate reports into *OutLoginUserId. Null-only: the
 * shared FIdentityLoginStep never touches the reported id, so this step keeps that out of the shared helper.
 */
struct FIdentityNullLoginStep : public FTestPipeline::FStep
{
	FIdentityNullLoginStep(int32 InLocalUserNum, const FOnlineAccountCredentials& InLocalAccount, FUniqueNetIdPtr* InOutLoginUserId)
		: LocalUserNum(InLocalUserNum)
		, LocalAccount(InLocalAccount)
		, OutLoginUserId(InOutLoginUserId)
	{}

	virtual ~FIdentityNullLoginStep()
	{
		if (OnlineIdentityPtr != nullptr && OnLoginCompleteDelegateHandle.IsValid())
		{
			OnlineIdentityPtr->ClearOnLoginCompleteDelegate_Handle(LocalUserNum, OnLoginCompleteDelegateHandle);
		}
	}

	enum class EState { LoginCall, LoginCalled, Done } State = EState::LoginCall;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
			case EState::LoginCall:
			{
				REQUIRE(OutLoginUserId != nullptr);
				OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

				// Results live in a shared block captured by value, so a late delegate call never touches a destroyed step.
				TSharedRef<FLoginResult> Result = LoginResult;
				OnLoginCompleteDelegateHandle = OnlineIdentityPtr->AddOnLoginCompleteDelegate_Handle(LocalUserNum, FOnLoginCompleteDelegate::CreateLambda([Result](int32 LoginLocalUserNum, bool bLoginWasSuccessful, const FUniqueNetId& LoginUserId, const FString& LoginError)
					{
						++Result->NumCompletions;
						Result->LoginLocalUserNum = LoginLocalUserNum;
						Result->bLoginWasSuccessful = bLoginWasSuccessful;
						if (bLoginWasSuccessful)
						{
							Result->LoginUserId = LoginUserId.AsShared();
						}
					}));

				State = EState::LoginCalled;
				REQUIRE(OnlineIdentityPtr->Login(LocalUserNum, LocalAccount));
				break;
			}

			case EState::LoginCalled:
			{
				if (LoginResult->NumCompletions == 0)
				{
					break;
				}

				OnlineIdentityPtr->ClearOnLoginCompleteDelegate_Handle(LocalUserNum, OnLoginCompleteDelegateHandle);
				CHECK(LoginResult->NumCompletions == 1);
				CHECK(LoginResult->bLoginWasSuccessful);
				CHECK(LoginResult->LoginLocalUserNum == LocalUserNum);
				*OutLoginUserId = LoginResult->LoginUserId;

				State = EState::Done;
				break;
			}

			case EState::Done:
			{
				return EContinuance::Done;
			}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	struct FLoginResult
	{
		int32 NumCompletions = 0;
		int32 LoginLocalUserNum = -1;
		bool bLoginWasSuccessful = false;
		FUniqueNetIdPtr LoginUserId;
	};

	int32 LocalUserNum = 0;
	FOnlineAccountCredentials LocalAccount = {};
	FUniqueNetIdPtr* OutLoginUserId = nullptr;
	IOnlineIdentityPtr OnlineIdentityPtr = nullptr;
	FDelegateHandle OnLoginCompleteDelegateHandle;
	TSharedRef<FLoginResult> LoginResult = MakeShared<FLoginResult>();
};

/* GetUniquePlayerId(LocalUserNum) is the valid Null id the login reported for that user. */
struct FIdentityNullGetUniquePlayerIdStep : public FTestPipeline::FStep
{
	FIdentityNullGetUniquePlayerIdStep(int32 InLocalUserNum, FUniqueNetIdPtr* InLoginUserId)
		: LocalUserNum(InLocalUserNum)
		, LoginUserId(InLoginUserId)
	{}

	virtual ~FIdentityNullGetUniquePlayerIdStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		REQUIRE(LoginUserId != nullptr);
		REQUIRE(LoginUserId->IsValid());

		FUniqueNetIdPtr UserId = OnlineIdentityPtr->GetUniquePlayerId(LocalUserNum);
		REQUIRE(UserId.IsValid());
		CHECK(UserId->IsValid());
		CHECK(UserId->GetType() == NULL_SUBSYSTEM);
		CHECK(*UserId == **LoginUserId);
		CHECK(OnlineIdentityPtr->GetLoginStatus(*UserId) == ELoginStatus::LoggedIn);

		// The id survives a string round trip through the same identity interface.
		FUniqueNetIdPtr RoundTripId = OnlineIdentityPtr->CreateUniquePlayerId(UserId->ToString());
		REQUIRE(RoundTripId.IsValid());
		CHECK(*RoundTripId == *UserId);

		return EContinuance::Done;
	}

protected:
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr* LoginUserId = nullptr;
};

/* GetUniquePlayerId(LocalUserNum) is nullptr for a local user number with no logged-in user (out of range or unused). */
struct FIdentityNullGetUniquePlayerIdNotFoundStep : public FTestPipeline::FStep
{
	FIdentityNullGetUniquePlayerIdNotFoundStep(int32 InLocalUserNum)
		: LocalUserNum(InLocalUserNum)
	{}

	virtual ~FIdentityNullGetUniquePlayerIdNotFoundStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		CAPTURE(LocalUserNum);
		CHECK(OnlineIdentityPtr->GetUniquePlayerId(LocalUserNum) == nullptr);
		CHECK(OnlineIdentityPtr->GetLoginStatus(LocalUserNum) == ELoginStatus::NotLoggedIn);

		return EContinuance::Done;
	}

protected:
	int32 LocalUserNum = 0;
};

/* GetPlatformUserIdFromUniqueNetId maps a logged-in user's id back to that local user's platform user. */
struct FIdentityNullGetPlatformUserIdStep : public FTestPipeline::FStep
{
	FIdentityNullGetPlatformUserIdStep(int32 InLocalUserNum, FUniqueNetIdPtr* InUserId)
		: LocalUserNum(InLocalUserNum)
		, UserId(InUserId)
	{}

	virtual ~FIdentityNullGetPlatformUserIdStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		REQUIRE(UserId != nullptr);
		REQUIRE(UserId->IsValid());

		const FPlatformUserId PlatformUserId = OnlineIdentityPtr->GetPlatformUserIdFromUniqueNetId(**UserId);
		CHECK(PlatformUserId.IsValid());
		CHECK(PlatformUserId == FPlatformMisc::GetPlatformUserForUserIndex(LocalUserNum));
		CHECK(OnlineIdentityPtr->GetLocalUserNumFromPlatformUserId(PlatformUserId) == LocalUserNum);

		return EContinuance::Done;
	}

protected:
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr* UserId = nullptr;
};

/* GetPlatformUserIdFromUniqueNetId is PLATFORMUSERID_NONE for a well-formed id that no local user is logged in with. */
struct FIdentityNullGetPlatformUserIdNotLocalStep : public FTestPipeline::FStep
{
	virtual ~FIdentityNullGetPlatformUserIdNotLocalStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		FUniqueNetIdPtr NotLocalUserId = OnlineIdentityPtr->CreateUniquePlayerId(IDENTITY_NULL_NOT_LOCAL_USER_ID);
		REQUIRE(NotLocalUserId.IsValid());
		REQUIRE(NotLocalUserId->IsValid());

		CHECK(OnlineIdentityPtr->GetPlatformUserIdFromUniqueNetId(*NotLocalUserId) == PLATFORMUSERID_NONE);

		return EContinuance::Done;
	}
};

/* GetPlayerNickname for a logged-in user: non-empty, the same by local user number and by id, and (Null) the id string. */
struct FIdentityNullGetPlayerNicknameStep : public FTestPipeline::FStep
{
	FIdentityNullGetPlayerNicknameStep(int32 InLocalUserNum, FUniqueNetIdPtr* InUserId)
		: LocalUserNum(InLocalUserNum)
		, UserId(InUserId)
	{}

	virtual ~FIdentityNullGetPlayerNicknameStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		REQUIRE(UserId != nullptr);
		REQUIRE(UserId->IsValid());

		const FString Nickname = OnlineIdentityPtr->GetPlayerNickname(LocalUserNum);
		CHECK(!Nickname.IsEmpty());
		CHECK(Nickname == OnlineIdentityPtr->GetPlayerNickname(**UserId));
		CHECK(Nickname == (*UserId)->ToString());

		return EContinuance::Done;
	}

protected:
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr* UserId = nullptr;
};

/* GetPlayerNickname(LocalUserNum) and the display name of that user's GetUserAccount entry, pinned to Null's current values. */
struct FIdentityNullGetPlayerNicknameAndDisplayNameStep : public FTestPipeline::FStep
{
	FIdentityNullGetPlayerNicknameAndDisplayNameStep(int32 InLocalUserNum, FUniqueNetIdPtr* InUserId)
		: LocalUserNum(InLocalUserNum)
		, UserId(InUserId)
	{}

	virtual ~FIdentityNullGetPlayerNicknameAndDisplayNameStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		REQUIRE(UserId != nullptr);
		REQUIRE(UserId->IsValid());

		TSharedPtr<FUserOnlineAccount> UserAccount = OnlineIdentityPtr->GetUserAccount(**UserId);
		REQUIRE(UserAccount.IsValid());

		const FString DisplayName = UserAccount->GetDisplayName();
		const FString Nickname = OnlineIdentityPtr->GetPlayerNickname(LocalUserNum);
		CHECK(!DisplayName.IsEmpty());
		CHECK(!Nickname.IsEmpty());
		// Pins current OnlineSubsystemNull behaviour (OnlineIdentityNull.h:23, OnlineIdentityNull.cpp:305); open question for the subsystem owner whether this is intended; update this assertion if it changes.
		CHECK(DisplayName == TEXT("DummyDisplayName"));
		CHECK(Nickname == (*UserId)->ToString());

		return EContinuance::Done;
	}

protected:
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr* UserId = nullptr;
};

/*
 * GetPlayerNickname for a local user number with no logged-in user returns Null's placeholder nickname
 * (OnlineIdentityNull.cpp, FOnlineIdentityNull::GetPlayerNickname), never a logged-in user's nickname.
 */
struct FIdentityNullGetPlayerNicknameNotFoundStep : public FTestPipeline::FStep
{
	FIdentityNullGetPlayerNicknameNotFoundStep(int32 InLocalUserNum, FUniqueNetIdPtr* InLoggedInUserId)
		: LocalUserNum(InLocalUserNum)
		, LoggedInUserId(InLoggedInUserId)
	{}

	virtual ~FIdentityNullGetPlayerNicknameNotFoundStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		REQUIRE(LoggedInUserId != nullptr);
		REQUIRE(LoggedInUserId->IsValid());

		CAPTURE(LocalUserNum);
		const FString Nickname = OnlineIdentityPtr->GetPlayerNickname(LocalUserNum);
		CHECK(Nickname == TEXT("NullUser"));
		CHECK(Nickname != OnlineIdentityPtr->GetPlayerNickname(**LoggedInUserId));

		return EContinuance::Done;
	}

protected:
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr* LoggedInUserId = nullptr;
};

/* GetAuthType is Null's auth type: the empty string, whether or not a user is logged in. */
struct FIdentityNullGetAuthTypeStep : public FTestPipeline::FStep
{
	virtual ~FIdentityNullGetAuthTypeStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

		CHECK(OnlineIdentityPtr->GetAuthType() == FString());

		return EContinuance::Done;
	}
};

/*
 * Calls GetUserPrivilege for each privilege, waits (bounded by the pipeline timeout) until every completion delegate has
 * fired, then ticks once more and checks each fired exactly once with the requested user and privilege and a NoFailures
 * result.
 */
struct FIdentityNullGetUserPrivilegeStep : public FTestPipeline::FStep
{
	FIdentityNullGetUserPrivilegeStep(FUniqueNetIdPtr* InUserId)
		: UserId(InUserId)
	{}

	virtual ~FIdentityNullGetUserPrivilegeStep() = default;

	enum class EState { CallGetUserPrivilege, WaitForCompletions, CheckCompletions, Done } State = EState::CallGetUserPrivilege;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
			case EState::CallGetUserPrivilege:
			{
				IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();

				REQUIRE(UserId != nullptr);
				REQUIRE(UserId->IsValid());

				// Results live in a shared array captured by value, so a late delegate call never touches a destroyed step.
				Completions->SetNum(Privileges.Num());
				for (int32 PrivilegeIndex = 0; PrivilegeIndex < Privileges.Num(); ++PrivilegeIndex)
				{
					TSharedRef<TArray<FCompletion>> CompletionsRef = Completions;
					OnlineIdentityPtr->GetUserPrivilege(**UserId, Privileges[PrivilegeIndex], IOnlineIdentity::FOnGetUserPrivilegeCompleteDelegate::CreateLambda([CompletionsRef, PrivilegeIndex](const FUniqueNetId& GetUserPrivilegeUniqueId, EUserPrivileges::Type GetUserPrivilegePrivilege, uint32 GetUserPrivilegePrivilegeResult)
						{
							FCompletion& Completion = (*CompletionsRef)[PrivilegeIndex];
							++Completion.Count;
							Completion.UserId = GetUserPrivilegeUniqueId.AsShared();
							Completion.Privilege = GetUserPrivilegePrivilege;
							Completion.Result = GetUserPrivilegePrivilegeResult;
						}));
				}

				State = EState::WaitForCompletions;
				break;
			}

			case EState::WaitForCompletions:
			{
				for (const FCompletion& Completion : *Completions)
				{
					if (Completion.Count < 1)
					{
						return EContinuance::ContinueStepping;
					}
				}

				// One more tick so a duplicate completion is caught below.
				State = EState::CheckCompletions;
				break;
			}

			case EState::CheckCompletions:
			{
				for (int32 PrivilegeIndex = 0; PrivilegeIndex < Privileges.Num(); ++PrivilegeIndex)
				{
					const FCompletion& Completion = (*Completions)[PrivilegeIndex];
					INFO("PrivilegeIndex " << PrivilegeIndex << ", completion count " << Completion.Count);
					CAPTURE(Completion.Result);
					CHECK(Completion.Count == 1);
					REQUIRE(Completion.UserId.IsValid());
					CHECK(*Completion.UserId == **UserId);
					CHECK(Completion.Privilege == Privileges[PrivilegeIndex]);
					CHECK(Completion.Result == (uint32)IOnlineIdentity::EPrivilegeResults::NoFailures);
				}

				State = EState::Done;
				break;
			}

			case EState::Done:
			{
				return EContinuance::Done;
			}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	struct FCompletion
	{
		int32 Count = 0;
		FUniqueNetIdPtr UserId;
		EUserPrivileges::Type Privilege = EUserPrivileges::CanPlay;
		uint32 Result = 0;
	};

	FUniqueNetIdPtr* UserId = nullptr;
	const TArray<EUserPrivileges::Type> Privileges = { EUserPrivileges::CanPlay, EUserPrivileges::CanPlayOnline, EUserPrivileges::CanCommunicateOnline, EUserPrivileges::CanUseUserGeneratedContent, EUserPrivileges::CanUserCrossPlay };
	TSharedRef<TArray<FCompletion>> Completions = MakeShared<TArray<FCompletion>>();
};
