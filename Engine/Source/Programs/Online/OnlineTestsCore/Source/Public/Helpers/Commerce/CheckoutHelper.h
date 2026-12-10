// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/CommerceCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FCheckoutHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FCommerceCheckout::Params;
	using ResultType = UE::Online::TOnlineResult<FCommerceCheckout>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FCheckoutHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FCheckoutHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		CommerceInterface = Services->GetCommerceInterface();
		REQUIRE(CommerceInterface);

		UE::Online::TOnlineAsyncOpHandle<UE::Online::FCommerceCheckout> CheckoutResult = CommerceInterface->Checkout(MoveTemp(*HelperParams.OpParams))
			.OnComplete([this, Promise = MoveTemp(Promise)](const ResultType& Result)
				{
					// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
					// throw through them and abort the process. A false result ends the test in FAsyncTestStep::Tick instead.
					bool bResultAsExpected = false;
					if (HelperParams.ExpectedError.IsSet())
					{
						// Strict: a success where an error is expected fails the test.
						CHECK_OP_ERROR(Result, HelperParams.ExpectedError->GetErrorValue());
						bResultAsExpected = !Result.IsOk() && Result.GetErrorValue() == HelperParams.ExpectedError->GetErrorValue();
					}
					else
					{
						// Check the result before reading it: GetOkValue() on an error is a fatal assert.
						CHECK_OP(Result);
						if (Result.IsOk())
						{
							CHECK(Result.GetOkValue().TransactionId.IsSet());
							bResultAsExpected = Result.GetOkValue().TransactionId.IsSet();
						}
					}
					Promise->SetValue(bResultAsExpected);
				});
	}

protected:
	FHelperParams HelperParams;
	UE::Online::ICommercePtr CommerceInterface = nullptr;
	TOptional<FString> TransactionId;
};