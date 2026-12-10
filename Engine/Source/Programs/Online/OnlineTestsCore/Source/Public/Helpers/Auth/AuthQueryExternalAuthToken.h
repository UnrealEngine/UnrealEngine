// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "AsyncTestStep.h"
#include "Online/AuthCommon.h"
#include "Online/Auth.h"
#include "Online/OnlineAsyncOp.h"
#include "Online/OnlineErrorDefinitions.h"
#include "Online/OnlineServicesCommon.h"
#include "OnlineCatchHelper.h"

using namespace UE::Online;

struct FAuthQueryExternalAuthTokenStep : public FAsyncTestStep
{
	FAuthQueryExternalAuthTokenStep(UE::Online::FAuthQueryExternalAuthToken::Params&& InQueryParams)
		:	QueryParams(MoveTemp(InQueryParams))
	{
	}

	virtual ~FAuthQueryExternalAuthTokenStep()
	{
		if (OnlineAuthPtr != nullptr)
		{
			OnlineAuthPtr = nullptr;
		}
	};

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		OnlineAuthPtr = Services->GetAuthInterface();
		REQUIRE(OnlineAuthPtr);

		OnlineAuthPtr->QueryExternalAuthToken(MoveTemp(QueryParams))
			.OnComplete([this, Promise = MoveTemp(Promise)](const TOnlineResult<FAuthQueryExternalAuthToken>& Op) mutable
				{
					// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
					// throw through them and abort the process. A false result ends the test in FAsyncTestStep::Tick instead.
					CHECK_OP(Op);
					bool bResultAsExpected = false;
					if (Op.IsOk())
					{
						const UE::Online::FExternalAuthToken ExternalAuthToken = Op.GetOkValue().ExternalAuthToken;
						CHECK(ExternalAuthToken.Type.IsValid());
						CHECK(!ExternalAuthToken.Data.IsEmpty());
						bResultAsExpected = ExternalAuthToken.Type.IsValid() && !ExternalAuthToken.Data.IsEmpty();
					}

					Promise->SetValue(bResultAsExpected);
				});
	}

protected:
	int32 LocalUserNum = 0;
	UE::Online::FAuthQueryExternalAuthToken::Params QueryParams;
	UE::Online::IAuthPtr OnlineAuthPtr = nullptr;
};