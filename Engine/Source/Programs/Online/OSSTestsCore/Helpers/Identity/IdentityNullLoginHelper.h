// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineIdentityInterface.h"
#include "OnlineError.h"
#include "OnlineSubsystem.h"

// Null-only steps for IdentityNullLoginTests.cpp. The shared login/logout helpers are left untouched.
// Delegates capture only a shared record (never the step), so a late delegate cannot touch a destroyed step.

enum class EIdentityNullLoginOp { Login, AutoLogin, Logout };

struct FIdentityNullLoginStatusChange
{
	int32 LocalUserNum = INDEX_NONE;
	ELoginStatus::Type OldStatus = ELoginStatus::NotLoggedIn;
	ELoginStatus::Type NewStatus = ELoginStatus::NotLoggedIn;
	FUniqueNetIdPtr NewId;
};

/** What one Login/AutoLogin/Logout call left behind: return value, completion delegate calls and status-changed calls. */
struct FIdentityNullLoginRecord
{
	bool bCalled = false;
	bool bReturnValue = false;
	int32 CompleteCount = 0;
	int32 CompleteLocalUserNum = INDEX_NONE;
	bool bCompleteWasSuccessful = false;
	FUniqueNetIdPtr CompleteUserId; // Login/AutoLogin only
	FString CompleteError;          // Login/AutoLogin only
	TArray<FIdentityNullLoginStatusChange> StatusChanges;
};

/**
 * Calls Login, AutoLogin or Logout for LocalUserNum and records the result.
 * The completion and OnLoginStatusChanged delegates are bound for ListenLocalUserNum (normally the same user).
 * If bExpectComplete, waits until the completion delegate fires, then one more tick, and checks it fired exactly once;
 * if it has not fired after MaxCompleteTicks ticks, fails with the op, users, return value and fire count.
 * Otherwise waits a few ticks and checks it never fired.
 */
struct FIdentityNullLoginOpStep : public FTestPipeline::FStep
{
	FIdentityNullLoginOpStep(EIdentityNullLoginOp InOp, int32 InLocalUserNum, int32 InListenLocalUserNum, bool bInExpectComplete, TSharedRef<FIdentityNullLoginRecord> InRecord, const FOnlineAccountCredentials& InCredentials = FOnlineAccountCredentials())
		: Op(InOp)
		, LocalUserNum(InLocalUserNum)
		, ListenLocalUserNum(InListenLocalUserNum)
		, bExpectComplete(bInExpectComplete)
		, Record(InRecord)
		, Credentials(InCredentials)
	{}

	virtual ~FIdentityNullLoginOpStep()
	{
		Unbind();
	}

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
			case EState::Call:
			{
				OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();
				REQUIRE(OnlineIdentityPtr.IsValid());
				Bind();

				Record->bCalled = true;
				switch (Op)
				{
					case EIdentityNullLoginOp::Login:     Record->bReturnValue = OnlineIdentityPtr->Login(LocalUserNum, Credentials); break;
					case EIdentityNullLoginOp::AutoLogin: Record->bReturnValue = OnlineIdentityPtr->AutoLogin(LocalUserNum); break;
					case EIdentityNullLoginOp::Logout:    Record->bReturnValue = OnlineIdentityPtr->Logout(LocalUserNum); break;
				}
				State = EState::Wait;
				break;
			}
			case EState::Wait:
			{
				if (bExpectComplete)
				{
					if (Record->CompleteCount > 0)
					{
						State = EState::Settle;
					}
					else if (++TicksWaited >= MaxCompleteTicks)
					{
						FAIL_CHECK(TCHAR_TO_ANSI(*FString::Printf(TEXT("%s completion delegate did not fire within %d ticks: LocalUserNum=%d, ListenLocalUserNum=%d, ReturnValue=%s, CompleteCount=%d"),
							OpName(), MaxCompleteTicks, LocalUserNum, ListenLocalUserNum, Record->bReturnValue ? TEXT("true") : TEXT("false"), Record->CompleteCount)));
						Unbind();
						return EContinuance::Done;
					}
				}
				else if (++TicksWaited >= NoCompleteTicks)
				{
					State = EState::Settle;
				}
				break;
			}
			case EState::Settle:
			{
				// One extra tick so a duplicate completion would be counted.
				CHECK(Record->CompleteCount == (bExpectComplete ? 1 : 0));
				Unbind();
				return EContinuance::Done;
			}
		}
		return EContinuance::ContinueStepping;
	}

private:
	const TCHAR* OpName() const
	{
		switch (Op)
		{
			case EIdentityNullLoginOp::Login:     return TEXT("Login");
			case EIdentityNullLoginOp::AutoLogin: return TEXT("AutoLogin");
			case EIdentityNullLoginOp::Logout:    return TEXT("Logout");
		}
		return TEXT("Unknown");
	}

	void Bind()
	{
		TSharedRef<FIdentityNullLoginRecord> LocalRecord = Record;
		if (Op == EIdentityNullLoginOp::Logout)
		{
			CompleteHandle = OnlineIdentityPtr->AddOnLogoutCompleteDelegate_Handle(ListenLocalUserNum, FOnLogoutCompleteDelegate::CreateLambda(
				[LocalRecord](int32 InLocalUserNum, bool bWasSuccessful)
				{
					++LocalRecord->CompleteCount;
					LocalRecord->CompleteLocalUserNum = InLocalUserNum;
					LocalRecord->bCompleteWasSuccessful = bWasSuccessful;
				}));
		}
		else
		{
			CompleteHandle = OnlineIdentityPtr->AddOnLoginCompleteDelegate_Handle(ListenLocalUserNum, FOnLoginCompleteDelegate::CreateLambda(
				[LocalRecord](int32 InLocalUserNum, bool bWasSuccessful, const FUniqueNetId& InUserId, const FString& InError)
				{
					++LocalRecord->CompleteCount;
					LocalRecord->CompleteLocalUserNum = InLocalUserNum;
					LocalRecord->bCompleteWasSuccessful = bWasSuccessful;
					LocalRecord->CompleteUserId = InUserId.AsShared();
					LocalRecord->CompleteError = InError;
				}));
		}

		StatusChangedHandle = OnlineIdentityPtr->AddOnLoginStatusChangedDelegate_Handle(ListenLocalUserNum, FOnLoginStatusChangedDelegate::CreateLambda(
			[LocalRecord](int32 InLocalUserNum, ELoginStatus::Type OldStatus, ELoginStatus::Type NewStatus, const FUniqueNetId& NewId)
			{
				LocalRecord->StatusChanges.Add(FIdentityNullLoginStatusChange{ InLocalUserNum, OldStatus, NewStatus, NewId.AsShared() });
			}));
	}

	void Unbind()
	{
		if (OnlineIdentityPtr.IsValid())
		{
			if (CompleteHandle.IsValid())
			{
				if (Op == EIdentityNullLoginOp::Logout)
				{
					OnlineIdentityPtr->ClearOnLogoutCompleteDelegate_Handle(ListenLocalUserNum, CompleteHandle);
				}
				else
				{
					OnlineIdentityPtr->ClearOnLoginCompleteDelegate_Handle(ListenLocalUserNum, CompleteHandle);
				}
			}
			if (StatusChangedHandle.IsValid())
			{
				OnlineIdentityPtr->ClearOnLoginStatusChangedDelegate_Handle(ListenLocalUserNum, StatusChangedHandle);
			}
			OnlineIdentityPtr = nullptr;
		}
	}

	enum class EState { Call, Wait, Settle } State = EState::Call;
	static constexpr int32 NoCompleteTicks = 3;
	// Bound on waiting for an expected completion, so a missing delegate fails with context instead of hitting the pipeline timeout.
	static constexpr int32 MaxCompleteTicks = 30;

	EIdentityNullLoginOp Op;
	int32 LocalUserNum;
	int32 ListenLocalUserNum;
	bool bExpectComplete;
	TSharedRef<FIdentityNullLoginRecord> Record;
	FOnlineAccountCredentials Credentials;
	IOnlineIdentityPtr OnlineIdentityPtr = nullptr;
	FDelegateHandle CompleteHandle;
	FDelegateHandle StatusChangedHandle;
	int32 TicksWaited = 0;
};

/**
 * Per-case reset: Null keeps identity state across cases (and logs in local user 0 at startup),
 * so log out every local user slot 0..MAX_LOCAL_PLAYERS-1 that is logged in and check each is NotLoggedIn before the case starts.
 * Resetting every slot keeps cases independent of order, e.g. a user left logged in by an earlier failed case.
 */
struct FIdentityNullEnsureAllLoggedOutStep : public FTestPipeline::FStep
{
	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();
		REQUIRE(OnlineIdentityPtr.IsValid());
		for (int32 LocalUserNum = 0; LocalUserNum < MAX_LOCAL_PLAYERS; ++LocalUserNum)
		{
			if (OnlineIdentityPtr->GetUniquePlayerId(LocalUserNum).IsValid())
			{
				// FOnlineIdentityNull::Logout completes synchronously.
				REQUIRE(OnlineIdentityPtr->Logout(LocalUserNum));
			}
			REQUIRE(OnlineIdentityPtr->GetUniquePlayerId(LocalUserNum) == nullptr);
			REQUIRE(OnlineIdentityPtr->GetLoginStatus(LocalUserNum) == ELoginStatus::NotLoggedIn);
		}
		return EContinuance::Done;
	}
};

struct FIdentityNullRevokeAuthTokenRecord
{
	int32 CompleteCount = 0;
	FUniqueNetIdPtr UserId;
	FOnlineError Error;
};

/**
 * Calls RevokeAuthToken for the user id LoginRecord->CompleteUserId, waits for the delegate, checks it fired exactly once;
 * if it has not fired after MaxCompleteTicks ticks, fails with the user and fire count.
 */
struct FIdentityNullRevokeAuthTokenStep : public FTestPipeline::FStep
{
	FIdentityNullRevokeAuthTokenStep(TSharedRef<FIdentityNullLoginRecord> InLoginRecord, TSharedRef<FIdentityNullRevokeAuthTokenRecord> InRecord)
		: LoginRecord(InLoginRecord)
		, Record(InRecord)
	{}

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
			case EState::Call:
			{
				IOnlineIdentityPtr OnlineIdentityPtr = OnlineSubsystem->GetIdentityInterface();
				REQUIRE(OnlineIdentityPtr.IsValid());
				REQUIRE(LoginRecord->CompleteUserId.IsValid());

				TSharedRef<FIdentityNullRevokeAuthTokenRecord> LocalRecord = Record;
				OnlineIdentityPtr->RevokeAuthToken(*LoginRecord->CompleteUserId, FOnRevokeAuthTokenCompleteDelegate::CreateLambda(
					[LocalRecord](const FUniqueNetId& InUserId, const FOnlineError& InError)
					{
						++LocalRecord->CompleteCount;
						LocalRecord->UserId = InUserId.AsShared();
						LocalRecord->Error = InError;
					}));
				State = EState::Wait;
				break;
			}
			case EState::Wait:
			{
				if (Record->CompleteCount > 0)
				{
					State = EState::Settle;
				}
				else if (++TicksWaited >= MaxCompleteTicks)
				{
					FAIL_CHECK(TCHAR_TO_ANSI(*FString::Printf(TEXT("RevokeAuthToken completion delegate did not fire within %d ticks: LoginLocalUserNum=%d, CompleteCount=%d"),
						MaxCompleteTicks, LoginRecord->CompleteLocalUserNum, Record->CompleteCount)));
					return EContinuance::Done;
				}
				break;
			}
			case EState::Settle:
			{
				CHECK(Record->CompleteCount == 1);
				return EContinuance::Done;
			}
		}
		return EContinuance::ContinueStepping;
	}

private:
	enum class EState { Call, Wait, Settle } State = EState::Call;
	// Bound on waiting for the completion, so a missing delegate fails with context instead of hitting the pipeline timeout.
	static constexpr int32 MaxCompleteTicks = 30;
	int32 TicksWaited = 0;
	TSharedRef<FIdentityNullLoginRecord> LoginRecord;
	TSharedRef<FIdentityNullRevokeAuthTokenRecord> Record;
};
