// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/SocialCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FGetBlockedUsersHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FGetBlockedUsers::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FGetBlockedUsers>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FGetBlockedUsersHelper(FHelperParams&& InHelperParams, const TOptional<uint32_t> InExpectedBlockedUsersNum = TOptional<uint32_t>())
		: HelperParams(MoveTemp(InHelperParams))
		, ExpectedBlockedUsersNum(InExpectedBlockedUsersNum)
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FGetBlockedUsersHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SocialInterface = Services->GetSocialInterface();
		REQUIRE(SocialInterface);

		ResultType Result = SocialInterface->GetBlockedUsers(MoveTemp(*HelperParams.OpParams));

		if (HelperParams.ExpectedError.IsSet())
		{
			// Strict: a success where an error is expected fails the test.
			REQUIRE_OP_ERROR(Result, HelperParams.ExpectedError->GetErrorValue());
		}
		else
		{
			// Check the result before reading it: GetOkValue() on an error is a fatal assert.
			REQUIRE_OP(Result);
			if (ExpectedBlockedUsersNum.IsSet())
			{
				CHECK(Result.GetOkValue().BlockedUsers.Num() == ExpectedBlockedUsersNum.GetValue());
			}
			else
			{
				CHECK(Result.GetOkValue().BlockedUsers.IsEmpty());
			}
		}
		Promise->SetValue(true);
	}

protected:
	FHelperParams HelperParams;
	TOptional<uint32_t> ExpectedBlockedUsersNum = TOptional<uint32_t>();
	UE::Online::ISocialPtr SocialInterface = nullptr;
};