// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "TestDriver.h"
#include "TestHarness.h"
#include "OnlineCatchHelper.h"
#include "Helpers/CompletionResultCheck.h"

#include "Online/AuthCommon.h"
#include "Online/OnlineAsyncOp.h"
#include "Online/Achievements.h"

struct FQueryAchievementDefinitionsHelper : public FTestPipeline::FStep
{
	using ParamsType = UE::Online::FQueryAchievementDefinitions::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FQueryAchievementDefinitions>;

	struct FHelperParams
	{
		ParamsType OpParams;
		TOptional<ResultType> ExpectedError;
	};

	FQueryAchievementDefinitionsHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
	}

	virtual ~FQueryAchievementDefinitionsHelper() = default;

	enum class EState { Init, Called, Done } State = EState::Init;

	virtual EContinuance Tick(const IOnlineServicesPtr& OnlineSubsystem) override
	{
		switch (State)
		{
		case EState::Init:
		{
			AchievementsInterface = OnlineSubsystem->GetAchievementsInterface();
			REQUIRE(AchievementsInterface);

			State = EState::Called;
			AchievementsInterface->QueryAchievementDefinitions(MoveTemp(HelperParams.OpParams))
			.OnComplete([this](const ResultType& Result)
			{
				// CHECK, not REQUIRE (see CompletionResultCheck.h): Tick REQUIREs the recorded result.
				bResultAsExpected = UE::OnlineTests::CheckCompletionResult(Result, HelperParams.ExpectedError);
				// Last, after the result is recorded (as UnlockAchievementsHelper does).
				State = EState::Done;
			});
			break;
		}
		}

		if (State == EState::Done)
		{
			REQUIRE(bResultAsExpected);
			return EContinuance::Done;
		}
		return EContinuance::ContinueStepping;
	}

protected:
	FHelperParams HelperParams;
	bool bResultAsExpected = false;

	UE::Online::IAchievementsPtr AchievementsInterface = nullptr;
};