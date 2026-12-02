// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/SessionsCommon.h"
#include "AsyncTestStep.h"
#include "OnlineCatchHelper.h"

struct FSendSessionInviteHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FSendSessionInvite::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FSendSessionInvite>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FSendSessionInviteHelper(FHelperParams&& InHelperParams, TFunction<void(const UE::Online::FSessionInviteId&)>&& InStateSaver = [](const UE::Online::FSessionInviteId&) {})
		: HelperParams(MoveTemp(InHelperParams))
		, StateSaver(InStateSaver)
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FSendSessionInviteHelper()
	{
		SessionsInviteReceivedHandle.Unbind();
	}

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SessionsInterface = Services->GetSessionsInterface();
		REQUIRE(SessionsInterface);

		
		SessionsInviteReceivedHandle = SessionsInterface->OnSessionInviteReceived().Add([this](const UE::Online::FSessionInviteReceived& SessionsInviteReceived)
			{
				StateSaver(SessionsInviteReceived.SessionInviteId);			
			});
			
		SessionsInterface->SendSessionInvite(MoveTemp(*HelperParams.OpParams))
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
	TFunction<void(const UE::Online::FSessionInviteId&)> StateSaver;
	UE::Online::FOnlineEventDelegateHandle SessionsInviteReceivedHandle;
};

struct FRejectSessionInviteHelper : public FAsyncTestStep
{
	using ParamsType = UE::Online::FRejectSessionInvite::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FRejectSessionInvite>;

	struct FHelperParams
	{
		ParamsType* OpParams = nullptr;
		TOptional<ResultType> ExpectedError;
	};

	FRejectSessionInviteHelper(FHelperParams&& InHelperParams, TFunction<void(const UE::Online::FSessionInviteId&)>&& InStateSaver = [](const UE::Online::FSessionInviteId&) {})
		: HelperParams(MoveTemp(InHelperParams))
	{
		REQUIRE(HelperParams.OpParams);
		REQUIRE((!HelperParams.ExpectedError.IsSet() || HelperParams.ExpectedError->IsError()));
	}

	virtual ~FRejectSessionInviteHelper() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		SessionsInterface = Services->GetSessionsInterface();
		REQUIRE(SessionsInterface);

		SessionsInterface->RejectSessionInvite(MoveTemp(*HelperParams.OpParams))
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
