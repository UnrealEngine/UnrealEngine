// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/CommerceCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FGetEntitlementsHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FCommerceGetEntitlements::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FCommerceGetEntitlements>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FGetEntitlementsHelper(FHelperParams&& InHelperParams, const TOptional<uint32_t> InExpectedEntitlementsNum = TOptional<uint32_t>())
		: HelperParams(MoveTemp(InHelperParams))
		, ExpectedEntitlementsNum(InExpectedEntitlementsNum)
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FGetEntitlementsHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		CommerceInterface = Services->GetCommerceInterface();
		REQUIRE(CommerceInterface);

		ResultType Result = CommerceInterface->GetEntitlements(MoveTemp(*HelperParams.OpParams));

		if (HelperParams.ExpectedError.IsSet())
		{
			// Strict: a success where an error is expected fails the test.
			REQUIRE_OP_ERROR(Result, HelperParams.ExpectedError->GetErrorValue());
		}
		else
		{
			// Check the result before reading it: GetOkValue() on an error is a fatal assert.
			REQUIRE_OP(Result);
			if (ExpectedEntitlementsNum.IsSet())
			{
				CHECK(Result.GetOkValue().Entitlements.Num() == ExpectedEntitlementsNum.GetValue());
			}
			else
			{
				CHECK(Result.GetOkValue().Entitlements.IsEmpty());
			}
		}
		Promise->SetValue(true);
	}

protected:
	FHelperParams HelperParams;
	TOptional<uint32_t> ExpectedEntitlementsNum = TOptional<uint32_t>();
	UE::Online::ICommercePtr CommerceInterface = nullptr;
	TArray<FEntitlement> Entitlements;
};