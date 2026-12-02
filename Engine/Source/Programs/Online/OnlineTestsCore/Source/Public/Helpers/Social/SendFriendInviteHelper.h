// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/SocialCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FSendFriendInviteHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FSendFriendInvite::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FSendFriendInvite>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FSendFriendInviteHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FSendFriendInviteHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SocialInterface = Services->GetSocialInterface();
		REQUIRE(SocialInterface);

		SocialInterface->SendFriendInvite(MoveTemp(*HelperParams.OpParams))
			.OnComplete([this, Promise = MoveTemp(Promise)](const ResultType& Result)
				{
					// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
					// throw through them and abort the process. A false result ends the test in FAsyncTestStep::Tick instead.
					bool bResultAsExpected = false;
					if (!HelperParams.ExpectedError.IsSet())
					{
						CHECK_OP(Result);
						bResultAsExpected = Result.IsOk();
					}
					else
					{
						// Strict: a success where an error is expected fails the test.
						CHECK_OP_ERROR(Result, HelperParams.ExpectedError->GetErrorValue());
						bResultAsExpected = !Result.IsOk() && Result.GetErrorValue() == HelperParams.ExpectedError->GetErrorValue();
					}
					Promise->SetValue(bResultAsExpected);
				});
	}

protected:
	FHelperParams HelperParams;
	UE::Online::ISocialPtr SocialInterface = nullptr;
};