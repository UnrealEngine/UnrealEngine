// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/SessionsCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FFindSessionsHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FFindSessions::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FFindSessions>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FFindSessionsHelper(FHelperParams&& InHelperParams, const TOptional<uint32_t> InExpecetedSessionsFound = TOptional<uint32_t>(), TFunction<void()>&& InLogPrinter = []() {})
		: HelperParams(MoveTemp(InHelperParams))
		, ExpecetedSessionsFound(InExpecetedSessionsFound)
		, LogPrinter(InLogPrinter)
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FFindSessionsHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{	
		SessionsInterface = Services->GetSessionsInterface();
		REQUIRE(SessionsInterface);

		SessionsInterface->FindSessions(MoveTemp(*HelperParams.OpParams))
			.OnComplete([this, Promise = MoveTemp(Promise)](const ResultType& Result)
				{
					if (!HelperParams.ExpectedError.IsSet())
					{
						// CHECK, not REQUIRE: this runs inside the sessions implementation's TFuture continuations, and a failed REQUIRE would
						// throw through them and abort the process. A failed search still fails the test; no later step reads its result,
						// so the step completes and the test runs its remaining steps (LeaveSession, logout).
						CHECK_OP(Result);
						if (!Result.IsOk())
						{
							Promise->SetValue(true);
							return;
						}

						if (ExpecetedSessionsFound.IsSet())
						{
							if (int32 IdsNum = Result.GetOkValue().FoundSessionIds.Num())
							{
								CHECK(IdsNum == ExpecetedSessionsFound.GetValue());
							}
							else
							{
								Promise->SetValue(false);
								return;
							}
						}
						else
						{
							CHECK(Result.GetOkValue().FoundSessionIds.IsEmpty());
						}

						Promise->SetValue(true);
					}
					else
					{
						ON_SCOPE_EXIT
						{
							Promise->SetValue(true);
						};
						// CHECK, not REQUIRE, as in the success branch: a throw here would still unwind through the implementation's continuations.
						const UE::Online::FOnlineError* ErrorValue = Result.TryGetErrorValue();
						CHECK(ErrorValue != nullptr);
						if (ErrorValue != nullptr)
						{
							CHECK(*ErrorValue == HelperParams.ExpectedError->GetErrorValue());
						}
					}
				});

		LogPrinter();
	}

protected:
	FHelperParams HelperParams;
	UE::Online::ISessionsPtr SessionsInterface = nullptr;
	TOptional<uint32_t> ExpecetedSessionsFound = TOptional<uint32_t>();
	TFunction<void()> LogPrinter;
};