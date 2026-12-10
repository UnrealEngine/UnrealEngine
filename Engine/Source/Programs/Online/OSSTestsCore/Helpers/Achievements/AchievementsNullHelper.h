// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineAchievementsInterface.h"
#include "OnlineSubsystem.h"

/**
 * Null-only achievements steps used by AchievementsNullTests.cpp.
 * The shared Achievements helpers are left untouched so every other service keeps its current expectations.
 */

/**
 * Calls WriteAchievements and waits until its completion delegate fires (the pipeline timeout bounds the wait).
 * Checks the delegate fired exactly once with the expected result and user, the resulting WriteState, and
 * how many OnAchievementUnlocked events fired for ExpectedUnlockedId (and that every unlock was for PlayerId and no other id was unlocked).
 * Delegates capture only shared state, never the step, so they are safe if they outlive it.
 */
struct FAchievementsNullWriteAchievementsStep : public FTestPipeline::FStep
{
	FAchievementsNullWriteAchievementsStep(FUniqueNetIdPtr* InPlayerId, FOnlineAchievementsWriteRef InWriteObject, bool bInExpectedSuccess, EOnlineAsyncTaskState::Type InExpectedWriteState, const FString& InExpectedUnlockedId, int32 InExpectedUnlockCount)
		: PlayerId(InPlayerId)
		, WriteObject(InWriteObject)
		, bExpectedSuccess(bInExpectedSuccess)
		, ExpectedWriteState(InExpectedWriteState)
		, ExpectedUnlockedId(InExpectedUnlockedId)
		, ExpectedUnlockCount(InExpectedUnlockCount)
	{}

	virtual ~FAchievementsNullWriteAchievementsStep()
	{
		ClearUnlockedHandle();
	}

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
			case EState::Init:
			{
				OnlineAchievementsPtr = OnlineSubsystem->GetAchievementsInterface();
				REQUIRE(OnlineAchievementsPtr != nullptr);
				REQUIRE(PlayerId != nullptr);
				REQUIRE(PlayerId->IsValid());

				TSharedRef<FSharedState> Captured = Shared;
				UnlockedHandle = OnlineAchievementsPtr->AddOnAchievementUnlockedDelegate_Handle(FOnAchievementUnlockedDelegate::CreateLambda([Captured](const FUniqueNetId& UnlockedPlayerId, const FString& UnlockedId)
					{
						Captured->Unlocks.Emplace(UnlockedPlayerId.AsShared(), UnlockedId);
					}));

				State = EState::Called;
				OnlineAchievementsPtr->WriteAchievements(*PlayerId->Get(), WriteObject, FOnAchievementsWrittenDelegate::CreateLambda([Captured](const FUniqueNetId& WrittenPlayerId, bool bWasSuccessful)
					{
						++Captured->NumCompletions;
						Captured->bWasSuccessful = bWasSuccessful;
						Captured->CompletedPlayerId = WrittenPlayerId.AsShared();
					}));
				break;
			}
			case EState::Called:
			{
				if (Shared->NumCompletions == 0)
				{
					break;
				}

				ClearUnlockedHandle();

				CHECK(Shared->NumCompletions == 1);
				CHECK(Shared->bWasSuccessful == bExpectedSuccess);
				REQUIRE(Shared->CompletedPlayerId.IsValid());
				CHECK(*Shared->CompletedPlayerId == *PlayerId->Get());
				CHECK(WriteObject->WriteState == ExpectedWriteState);

				int32 NumExpectedUnlocks = 0;
				for (const TPair<FUniqueNetIdRef, FString>& Unlock : Shared->Unlocks)
				{
					const FString& UnlockedId = Unlock.Value;
					CAPTURE(UnlockedId);
					CHECK(*Unlock.Key == *PlayerId->Get());
					CHECK(UnlockedId.Equals(ExpectedUnlockedId, ESearchCase::CaseSensitive));
					if (UnlockedId.Equals(ExpectedUnlockedId, ESearchCase::CaseSensitive))
					{
						++NumExpectedUnlocks;
					}
				}
				CHECK(NumExpectedUnlocks == ExpectedUnlockCount);

				State = EState::Done;
				return EContinuance::Done;
			}
			case EState::Done:
			{
				return EContinuance::Done;
			}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	struct FSharedState
	{
		int32 NumCompletions = 0;
		bool bWasSuccessful = false;
		FUniqueNetIdPtr CompletedPlayerId;
		TArray<TPair<FUniqueNetIdRef, FString>> Unlocks;
	};

	void ClearUnlockedHandle()
	{
		if (OnlineAchievementsPtr.IsValid() && UnlockedHandle.IsValid())
		{
			OnlineAchievementsPtr->ClearOnAchievementUnlockedDelegate_Handle(UnlockedHandle);
		}
	}

	enum class EState { Init, Called, Done } State = EState::Init;

	FUniqueNetIdPtr* PlayerId = nullptr;
	FOnlineAchievementsWriteRef WriteObject;
	bool bExpectedSuccess = true;
	EOnlineAsyncTaskState::Type ExpectedWriteState = EOnlineAsyncTaskState::Done;
	FString ExpectedUnlockedId;
	int32 ExpectedUnlockCount = 0;

	IOnlineAchievementsPtr OnlineAchievementsPtr = nullptr;
	FDelegateHandle UnlockedHandle;
	TSharedRef<FSharedState> Shared = MakeShared<FSharedState>();
};
