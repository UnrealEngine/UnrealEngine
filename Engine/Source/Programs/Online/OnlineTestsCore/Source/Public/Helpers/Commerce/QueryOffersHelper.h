// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/CommerceCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"
#include "Helpers/CompletionResultCheck.h"

struct FQueryOffersHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FCommerceQueryOffers::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FCommerceQueryOffers>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FQueryOffersHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FQueryOffersHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		CommerceInterface = Services->GetCommerceInterface();
		REQUIRE(CommerceInterface);

		CommerceInterface->QueryOffers(MoveTemp(*HelperParams.OpParams))
			.OnComplete([this, Promise = MoveTemp(Promise)](const ResultType& Result)
				{
					// CHECK, not REQUIRE (see CompletionResultCheck.h): a false result ends the test in FAsyncTestStep::Tick.
					Promise->SetValue(UE::OnlineTests::CheckCompletionResultStrict(Result, HelperParams.ExpectedError));
				});
	}

protected:
	FHelperParams HelperParams;
	UE::Online::ICommercePtr CommerceInterface = nullptr;
};