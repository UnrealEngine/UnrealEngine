// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/CommerceCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"
#include "Online/OnlineServicesLog.h"

struct FRedeemEntitlementsHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FCommerceRedeemEntitlement::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FCommerceRedeemEntitlement>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FRedeemEntitlementsHelper(FHelperParams&& InHelperParams, TSharedPtr<FString> InEntitlementId)
		:	HelperParams(MoveTemp(InHelperParams))
		,	EntitlementId(InEntitlementId)
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FRedeemEntitlementsHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		HelperParams.OpParams->EntitlementId = *EntitlementId;

		CommerceInterface = Services->GetCommerceInterface();
		REQUIRE(CommerceInterface);

		if (!HelperParams.ExpectedError.IsSet())
		{
			CommerceInterface->RedeemEntitlement(MoveTemp(*HelperParams.OpParams))
				.OnComplete([this, Promise = MoveTemp(Promise)](const ResultType& Result)
					{
						// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
						// throw through them and abort the process. A false result ends the test in FAsyncTestStep::Tick instead.
						CHECK_OP(Result);
						Promise->SetValue(Result.IsOk());
					});
		}
		else
		{
			ELogVerbosity::Type OldVerbosity = LogOnlineServices.GetVerbosity();
			LogOnlineServices.SetVerbosity(ELogVerbosity::NoLogging);
			CommerceInterface->RedeemEntitlement(MoveTemp(*HelperParams.OpParams))
				.OnComplete([this, OldVerbosity, Promise = MoveTemp(Promise)](const ResultType& Result)
					{
						LogOnlineServices.SetVerbosity(OldVerbosity);
						// CHECK, not REQUIRE (see above). Strict: a success where an error is expected fails the test.
						CHECK_OP_ERROR(Result, HelperParams.ExpectedError->GetErrorValue());
						Promise->SetValue(!Result.IsOk() && Result.GetErrorValue() == HelperParams.ExpectedError->GetErrorValue());
					});
		}

	}

protected:
	FHelperParams HelperParams;
	TSharedPtr<FString> EntitlementId;
	UE::Online::ICommercePtr CommerceInterface = nullptr;
};