// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/SessionsCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FAddSessionMemberHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FAddSessionMember::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FAddSessionMember>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FAddSessionMemberHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FAddSessionMemberHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SessionsInterface = Services->GetSessionsInterface();
		REQUIRE(SessionsInterface);

		SessionsInterface->AddSessionMember(MoveTemp(*HelperParams.OpParams))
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

struct FRemoveSessionMemberHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FRemoveSessionMember::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FRemoveSessionMember>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FRemoveSessionMemberHelper(FHelperParams&& InHelperParams)
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FRemoveSessionMemberHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SessionsInterface = Services->GetSessionsInterface();
		REQUIRE(SessionsInterface);

		SessionsInterface->RemoveSessionMember(MoveTemp(*HelperParams.OpParams))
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