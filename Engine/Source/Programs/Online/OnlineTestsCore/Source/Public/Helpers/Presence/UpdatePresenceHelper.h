// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AsyncTestStep.h"
#include "Online/Presence.h"
#include "OnlineCatchHelper.h"

using namespace UE::Online;
class FUpdatePresenceHelper : public FAsyncTestStep
{
public:
	FUpdatePresenceHelper(FAccountId InLocalAccountId, TSharedRef<FUserPresence> InPresence)
		: LocalAccountId(InLocalAccountId)
		, Presence(InPresence)
	{

	}

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		IPresencePtr PresencePtr = Services->GetPresenceInterface();
		PresencePtr->UpdatePresence({ LocalAccountId, Presence })
		.OnComplete([this, Promise](const TOnlineResult<FUpdatePresence> Result) mutable
		{
			CHECK_OP(Result);
			// Report the outcome so a failed update ends the test here instead of later steps reading presence that was never set.
			Promise->SetValue(Result.IsOk());
		});
	}

protected:
	FAccountId LocalAccountId;
	TSharedRef<FUserPresence> Presence;
};