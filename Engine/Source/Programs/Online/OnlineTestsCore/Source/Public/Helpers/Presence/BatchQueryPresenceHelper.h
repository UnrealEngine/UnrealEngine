// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AsyncTestStep.h"
#include "Online/Presence.h"
#include "OnlineCatchHelper.h"

using namespace UE::Online;
class FBatchQueryPresenceHelper : public FAsyncTestStep
{
public:
	FBatchQueryPresenceHelper(FAccountId InLocalAccountId, TArray<FAccountId>& InTargetAccountIds, TArray<TSharedRef<const FUserPresence>>& InOutPresences, bool inBListenForChanges = false)
		: LocalAccountId(InLocalAccountId)
		, TargetAccountIds(InTargetAccountIds)
		, OutPresences(InOutPresences)
		, bListenForChanges(inBListenForChanges)
	{

	}

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		IPresencePtr Presence = Services->GetPresenceInterface();

		Presence->BatchQueryPresence({ LocalAccountId, TargetAccountIds, bListenForChanges })
		.OnComplete([this, Promise](const TOnlineResult<FBatchQueryPresence> Result) mutable
		{
			// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
			// throw through them and abort the process. A false result ends the test in the async step instead.
			CHECK_OP(Result);
			if (Result.IsOk())
			{
				OutPresences = Result.GetOkValue().Presences;
			}
			Promise->SetValue(Result.IsOk());
		});
	}

protected:
	FAccountId LocalAccountId;
	TArray<FAccountId>& TargetAccountIds;
	TArray<TSharedRef<const FUserPresence>>& OutPresences;
	bool bListenForChanges;
};