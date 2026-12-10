// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/Achievements/QueryAchievementDefinitionsHelper.h"
#include "Helpers/Achievements/QueryAchievementStatesHelper.h"
#include "Helpers/Achievements/UnlockAchievementsHelper.h"
#include "Helpers/LambdaStep.h"
#include "Online/Achievements.h"
#include "Online/AchievementsErrors.h"
#include "OnlineCatchHelper.h"

// GetAchievementStateTests.cpp covers values after QueryAchievementStates, Not Found, and Invalid State with definitions
// queried but states not. This file adds (Null only): values after UnlockAchievements, Invalid User, Invalid State with
// nothing queried and OnAchievementStateUpdated.

#define ACHIEVEMENTS_TAG "[suite_achievements]"
#define EG_ACHIEVEMENTS_STATE_VALUES_TAG ACHIEVEMENTS_TAG "[getachievementstate][achievementstatevalues]"
#define EG_ACHIEVEMENTS_STATE_VALUES_UNLOCK_TAG ACHIEVEMENTS_TAG "[getachievementstate][achievementstatevalues][unlockachievements]"
#define EG_ACHIEVEMENTS_STATE_UPDATED_EVENT_TAG ACHIEVEMENTS_TAG "[unlockachievements][onachievementstateupdated]"

#define ACHIEVEMENTS_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, ACHIEVEMENTS_TAG __VA_ARGS__)

namespace AchievementStateTestsPrivate
{
	// Configured in [OnlineServices.Null.Achievements] (OnlineTests, OnlineServicesNullTests).
	// Values and most error codes below are Null semantics; those cases skip on other services.
	const TCHAR* const FirstAchievementId = TEXT("test_unlockachievements");
	const TCHAR* const SecondAchievementId = TEXT("FAKE_ACHIEVEMENT");

	TOnlineResult<FGetAchievementState> GetState(const IOnlineServicesPtr& OnlineSubsystem, const FAccountId& AccountId, const FString& AchievementId)
	{
		IAchievementsPtr AchievementsInterface = OnlineSubsystem->GetAchievementsInterface();
		REQUIRE(AchievementsInterface);
		return AchievementsInterface->GetAchievementState({ AccountId, AchievementId });
	}
}

ACHIEVEMENTS_TEST_CASE("Get Achievement State values after UnlockAchievements", EG_ACHIEVEMENTS_STATE_VALUES_UNLOCK_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: fresh per-run achievement state and Null config achievement ids");
	}

	using namespace AchievementStateTestsPrivate;

	FAccountId AccountId;
	FDateTime TimeBeforeUnlock;
	FDateTime TimeAfterUnlock;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FQueryAchievementDefinitionsHelper::FHelperParams QueryDefinitionsHelperParams;
	QueryDefinitionsHelperParams.OpParams.LocalAccountId = AccountId;

	FQueryAchievementStatesHelper::FHelperParams QueryStatesHelperParams;
	QueryStatesHelperParams.OpParams.LocalAccountId = AccountId;

	FUnlockAchievementsHelper::FHelperParams UnlockAchievementsHelperParams;
	UnlockAchievementsHelperParams.OpParams.LocalAccountId = AccountId;
	UnlockAchievementsHelperParams.OpParams.AchievementIds = { FirstAchievementId };

	LoginPipeline.EmplaceStep<FQueryAchievementDefinitionsHelper>(MoveTemp(QueryDefinitionsHelperParams))
		.EmplaceStep<FQueryAchievementStatesHelper>(MoveTemp(QueryStatesHelperParams))
		.EmplaceLambda([&TimeBeforeUnlock](const IOnlineServicesPtr& OnlineSubsystem)
		{
			TimeBeforeUnlock = FDateTime::UtcNow();
		})
		.EmplaceStep<FUnlockAchievementsHelper>(MoveTemp(UnlockAchievementsHelperParams))
		.EmplaceLambda([&AccountId, &TimeBeforeUnlock, &TimeAfterUnlock](const IOnlineServicesPtr& OnlineSubsystem)
		{
			TimeAfterUnlock = FDateTime::UtcNow();

			const TOnlineResult<FGetAchievementState> UnlockedResult = GetState(OnlineSubsystem, AccountId, FirstAchievementId);
			REQUIRE_OP(UnlockedResult);
			const FAchievementState& UnlockedState = UnlockedResult.GetOkValue().AchievementState;
			CHECK(UnlockedState.AchievementId == FirstAchievementId);
			CHECK(UnlockedState.Progress == 1.0f);
			CAPTURE(UnlockedState.UnlockTime.ToIso8601(), TimeBeforeUnlock.ToIso8601(), TimeAfterUnlock.ToIso8601());
			CHECK(UnlockedState.UnlockTime != FDateTime());
			CHECK(UnlockedState.UnlockTime >= TimeBeforeUnlock);
			CHECK(UnlockedState.UnlockTime <= TimeAfterUnlock);

			// The achievement that was not unlocked is unchanged.
			const TOnlineResult<FGetAchievementState> LockedResult = GetState(OnlineSubsystem, AccountId, SecondAchievementId);
			REQUIRE_OP(LockedResult);
			const FAchievementState& LockedState = LockedResult.GetOkValue().AchievementState;
			CHECK(LockedState.Progress == 0.0f);
			CHECK(LockedState.UnlockTime == FDateTime());
		});

	RunToCompletion();
}

ACHIEVEMENTS_TEST_CASE("Get Achievement State errors (Invalid User)", EG_ACHIEVEMENTS_STATE_VALUES_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: other services' login check unverified");
	}

	// Null checks login before reading any state or the achievement id, so an unset account id returns InvalidUser.
	using namespace AchievementStateTestsPrivate;

	FAccountId AccountId;
	FAccountId NotLoggedInAccountId;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	LoginPipeline.EmplaceLambda([&NotLoggedInAccountId](const IOnlineServicesPtr& OnlineSubsystem)
	{
		const TOnlineResult<FGetAchievementState> Result = GetState(OnlineSubsystem, NotLoggedInAccountId, FirstAchievementId);
		REQUIRE_OP_ERROR(Result, Errors::InvalidUser());
	});

	RunToCompletion();
}

ACHIEVEMENTS_TEST_CASE("Get Achievement State errors (Invalid State, nothing queried)", EG_ACHIEVEMENTS_STATE_VALUES_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: InvalidState when neither definitions nor states were queried (other services may cache state)");
	}

	using namespace AchievementStateTestsPrivate;

	FAccountId AccountId;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	// No QueryAchievementDefinitions / QueryAchievementStates at all (FAchievementsNull::GetAchievementState returns InvalidState).
	LoginPipeline.EmplaceLambda([&AccountId](const IOnlineServicesPtr& OnlineSubsystem)
	{
		const TOnlineResult<FGetAchievementState> Result = GetState(OnlineSubsystem, AccountId, FirstAchievementId);
		REQUIRE_OP_ERROR(Result, Errors::InvalidState());
	});

	RunToCompletion();
}

ACHIEVEMENTS_TEST_CASE("OnAchievementStateUpdated fires once per UnlockAchievements", EG_ACHIEVEMENTS_STATE_UPDATED_EVENT_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: fresh per-run achievement state, one event per unlock call, Null config achievement ids");
	}

	using namespace AchievementStateTestsPrivate;

	FAccountId AccountId;
	TArray<FAchievementStateUpdated> ReceivedEvents;
	FOnlineEventDelegateHandle EventHandle;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FQueryAchievementDefinitionsHelper::FHelperParams QueryDefinitionsHelperParams;
	QueryDefinitionsHelperParams.OpParams.LocalAccountId = AccountId;

	FQueryAchievementStatesHelper::FHelperParams QueryStatesHelperParams;
	QueryStatesHelperParams.OpParams.LocalAccountId = AccountId;

	FUnlockAchievementsHelper::FHelperParams UnlockBothHelperParams;
	UnlockBothHelperParams.OpParams.LocalAccountId = AccountId;
	UnlockBothHelperParams.OpParams.AchievementIds = { FirstAchievementId, SecondAchievementId };

	// A failed unlock must not fire the event.
	FUnlockAchievementsHelper::FHelperParams UnlockAgainHelperParams;
	UnlockAgainHelperParams.OpParams.LocalAccountId = AccountId;
	UnlockAgainHelperParams.OpParams.AchievementIds = { FirstAchievementId };
	UnlockAgainHelperParams.ExpectedError = FUnlockAchievementsHelper::ResultType(Errors::Achievements::AlreadyUnlocked());

	LoginPipeline.EmplaceStep<FQueryAchievementDefinitionsHelper>(MoveTemp(QueryDefinitionsHelperParams))
		.EmplaceStep<FQueryAchievementStatesHelper>(MoveTemp(QueryStatesHelperParams))
		.EmplaceLambda([&ReceivedEvents, &EventHandle](const IOnlineServicesPtr& OnlineSubsystem)
		{
			IAchievementsPtr AchievementsInterface = OnlineSubsystem->GetAchievementsInterface();
			REQUIRE(AchievementsInterface);
			EventHandle = AchievementsInterface->OnAchievementStateUpdated().Add([&ReceivedEvents](const FAchievementStateUpdated& Event)
			{
				ReceivedEvents.Add(Event);
			});
		})
		.EmplaceStep<FUnlockAchievementsHelper>(MoveTemp(UnlockBothHelperParams))
		.EmplaceLambda([&AccountId, &ReceivedEvents](const IOnlineServicesPtr& OnlineSubsystem)
		{
			REQUIRE(ReceivedEvents.Num() == 1);
			CHECK(ReceivedEvents[0].LocalAccountId == AccountId);
			CHECK(ReceivedEvents[0].AchievementIds.Num() == 2);
			CHECK(ReceivedEvents[0].AchievementIds.Contains(FirstAchievementId));
			CHECK(ReceivedEvents[0].AchievementIds.Contains(SecondAchievementId));
		})
		.EmplaceStep<FUnlockAchievementsHelper>(MoveTemp(UnlockAgainHelperParams))
		.EmplaceLambda([&ReceivedEvents, &EventHandle](const IOnlineServicesPtr& OnlineSubsystem)
		{
			CHECK(ReceivedEvents.Num() == 1);
			// Unbind before RunToCompletion destroys the services instance.
			EventHandle.Unbind();
		});

	RunToCompletion();
}
