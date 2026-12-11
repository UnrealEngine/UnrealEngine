// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineLeaderboardInterface.h"
#include "OnlineSubsystem.h"

/**
 * Leaderboard read step for the Null-only cases in Tests/Leaderboards/LeaderboardsNullTests.cpp.
 * The shared read steps (LeaderboardsReadLeaderboardsHelper.h, LeaderboardsReadLeaderboardsForFriendsHelper.h) are
 * used by every service and are left unchanged.
 *
 * IssueRead starts the read (ReadLeaderboards or ReadLeaderboardsForFriends) and returns the call's result.
 * If the call returns false the step fails at once (the delegate will not fire). Otherwise the step waits until OnLeaderboardReadComplete fires (the pipeline timeout bounds the wait), checks it fired
 * exactly once with bExpectedSuccess, then passes the read object to VerifyRead.
 */
struct FLeaderboardsNullReadStep : public FTestPipeline::FStep
{
	using FIssueRead = TFunction<bool(IOnlineLeaderboards&, FOnlineLeaderboardReadRef&)>;
	using FVerifyRead = TFunction<void(FOnlineLeaderboardRead&)>;

	FLeaderboardsNullReadStep(FOnlineLeaderboardReadRef InReadObject, bool bInExpectedSuccess, FIssueRead&& InIssueRead, FVerifyRead&& InVerifyRead)
		: ReadObject(InReadObject)
		, bExpectedSuccess(bInExpectedSuccess)
		, IssueRead(MoveTemp(InIssueRead))
		, VerifyRead(MoveTemp(InVerifyRead))
	{
		WaitForCompletion = true;
	}

	virtual ~FLeaderboardsNullReadStep()
	{
		ClearReadDelegate();
	}

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
		case EState::Init:
		{
			OnlineLeaderboardsPtr = OnlineSubsystem->GetLeaderboardsInterface();
			REQUIRE(OnlineLeaderboardsPtr != nullptr);

			// The delegate captures only the shared result, never this step.
			TSharedRef<FReadResult> LocalResult = Result;
			ReadCompleteHandle = OnlineLeaderboardsPtr->AddOnLeaderboardReadCompleteDelegate_Handle(
				FOnLeaderboardReadCompleteDelegate::CreateLambda([LocalResult](bool bWasSuccessful)
				{
					++LocalResult->NumCalls;
					LocalResult->bWasSuccessful = bWasSuccessful;
				}));

			State = EState::Waiting;
			const bool bReadStarted = IssueRead(*OnlineLeaderboardsPtr, ReadObject);
			if (!bReadStarted)
			{
				ClearReadDelegate();
				FAIL_CHECK("FLeaderboardsNullReadStep: read call returned false; OnLeaderboardReadComplete will not fire");
				State = EState::Done;
				return EContinuance::Done;
			}
			return EContinuance::ContinueStepping;
		}
		case EState::Waiting:
		{
			if (Result->NumCalls == 0)
			{
				return EContinuance::ContinueStepping;
			}

			ClearReadDelegate();
			CHECK(Result->NumCalls == 1);
			CHECK(Result->bWasSuccessful == bExpectedSuccess);
			VerifyRead(*ReadObject);

			State = EState::Done;
			return EContinuance::Done;
		}
		case EState::Done:
		default:
			return EContinuance::Done;
		}
	}

protected:
	struct FReadResult
	{
		int32 NumCalls = 0;
		bool bWasSuccessful = false;
	};

	void ClearReadDelegate()
	{
		if (OnlineLeaderboardsPtr != nullptr && ReadCompleteHandle.IsValid())
		{
			OnlineLeaderboardsPtr->ClearOnLeaderboardReadCompleteDelegate_Handle(ReadCompleteHandle);
		}
	}

	enum class EState { Init, Waiting, Done } State = EState::Init;

	IOnlineLeaderboardsPtr OnlineLeaderboardsPtr;
	FOnlineLeaderboardReadRef ReadObject;
	bool bExpectedSuccess = true;
	FIssueRead IssueRead;
	FVerifyRead VerifyRead;
	FDelegateHandle ReadCompleteHandle;
	TSharedRef<FReadResult> Result = MakeShared<FReadResult>();
};
