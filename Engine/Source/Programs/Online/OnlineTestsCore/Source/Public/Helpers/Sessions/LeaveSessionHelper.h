// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/SessionsCommon.h"
#include "OnlineCatchHelper.h"
#include "AsyncTestStep.h"

struct FLeaveSessionHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FLeaveSession::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FLeaveSession>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FLeaveSessionHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FLeaveSessionHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SessionsInterface = Services->GetSessionsInterface();
		REQUIRE(SessionsInterface);

		SessionsInterface->LeaveSession(MoveTemp(*HelperParams.OpParams))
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
					const UE::Online::FOnlineError* ErrorValuePtr = Result.TryGetErrorValue();
					CHECK(ErrorValuePtr != nullptr);
					if (ErrorValuePtr != nullptr)
					{
						CHECK(*ErrorValuePtr == HelperParams.ExpectedError->GetErrorValue());
						bResultAsExpected = *ErrorValuePtr == HelperParams.ExpectedError->GetErrorValue();
					}
				}
				Promise->SetValue(bResultAsExpected);
			});
	}

protected:
	FHelperParams HelperParams;
	UE::Online::ISessionsPtr SessionsInterface = nullptr;

};