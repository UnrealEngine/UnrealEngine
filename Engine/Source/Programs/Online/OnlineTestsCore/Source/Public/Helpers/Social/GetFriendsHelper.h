// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/SocialCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FGetFriendsHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FGetFriends::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FGetFriends>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FGetFriendsHelper(FHelperParams&& InHelperParams, const TOptional<uint32_t> InExpectedFriendsNum = TOptional<uint32_t>())
		: HelperParams(MoveTemp(InHelperParams))
		, ExpectedFriendsNum(InExpectedFriendsNum)
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FGetFriendsHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SocialInterface = Services->GetSocialInterface();
		REQUIRE(SocialInterface);

		ResultType Result = SocialInterface->GetFriends(MoveTemp(*HelperParams.OpParams));
		
		if (HelperParams.ExpectedError.IsSet())
		{
			// Strict: a success where an error is expected fails the test.
			REQUIRE_OP_ERROR(Result, HelperParams.ExpectedError->GetErrorValue());
		}
		else
		{
			// Check the result before reading it: GetOkValue() on an error is a fatal assert.
			REQUIRE_OP(Result);
			if (ExpectedFriendsNum.IsSet())
			{
				CHECK(Result.GetOkValue().Friends.Num() == ExpectedFriendsNum.GetValue());
			}
			else
			{
				CHECK(Result.GetOkValue().Friends.IsEmpty());
			}
		}
		Promise->SetValue(true);
	}

protected:
	FHelperParams HelperParams;
	TOptional<uint32_t> ExpectedFriendsNum = TOptional<uint32_t>();
	UE::Online::ISocialPtr SocialInterface = nullptr;
};