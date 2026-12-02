// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "TestDriver.h"
#include "TestHarness.h"
#include "OnlineCatchHelper.h"
#include "OnlineCatchStringMakers.h"

#include "Online/AuthCommon.h"
#include "Online/OnlineAsyncOp.h"
#include "Online/Achievements.h"

struct FQueryAchievementStatesHelper : public FTestPipeline::FStep
{
	using ParamsType = UE::Online::FQueryAchievementStates::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FQueryAchievementStates>;

	struct FHelperParams
	{
		ParamsType OpParams;
		TOptional<ResultType> ExpectedError;
	};

	FQueryAchievementStatesHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FQueryAchievementStatesHelper() = default;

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
			AchievementsInterface->QueryAchievementStates(MoveTemp(HelperParams.OpParams))
			.OnComplete([this](const ResultType& Result)
			{
				// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
				// throw through them and abort the process. Tick REQUIREs the recorded result instead.
				if (!HelperParams.ExpectedError.IsSet())
				{
					CHECK_OP(Result);
					bResultAsExpected = Result.IsOk();
				}
				else
				{
					const UE::Online::FOnlineError* ErrorValuePtr = Result.TryGetErrorValue();
					CHECK(ErrorValuePtr != nullptr);
					if (ErrorValuePtr != nullptr)
					{
						CHECK(*ErrorValuePtr == HelperParams.ExpectedError->GetErrorValue());
						bResultAsExpected = *ErrorValuePtr == HelperParams.ExpectedError->GetErrorValue();
					}
				}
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