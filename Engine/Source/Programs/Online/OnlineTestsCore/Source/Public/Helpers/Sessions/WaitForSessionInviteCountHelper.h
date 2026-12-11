// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/Sessions.h"
#include "OnlineCatchHelper.h"
#include "TestDriver.h"

// Polls LocalAccountId's invite cache until it holds ExpectedNum invites (added by Send, removed by Reject) or TimeoutSeconds
// pass; a timeout fails the test case (FAIL_CHECK) and the pipeline goes on. All steps share the pipeline timeout.
struct FWaitForSessionInviteCountHelper : public FTestPipeline::FStep
{
	FWaitForSessionInviteCountHelper(const UE::Online::FAccountId& InLocalAccountId, int32 InExpectedNum, double InTimeoutSeconds = 10.0)
		: LocalAccountId(InLocalAccountId)
		, ExpectedNum(InExpectedNum)
		, TimeoutSeconds(InTimeoutSeconds)
	{
	}

	virtual EContinuance Tick(const IOnlineServicesPtr& OnlineSubsystem) override
	{
		const double Now = FPlatformTime::Seconds();
		if (StartTime < 0.0)
		{
			StartTime = Now;
		}

		UE::Online::FGetAllSessionInvites::Params Params;
		Params.LocalAccountId = LocalAccountId;
		const UE::Online::TOnlineResult<UE::Online::FGetAllSessionInvites> Result = OnlineSubsystem->GetSessionsInterface()->GetAllSessionInvites(MoveTemp(Params));
		const int32 Num = Result.IsOk() ? Result.GetOkValue().SessionInvites.Num() : INDEX_NONE;
		if (Num == ExpectedNum)
		{
			return EContinuance::Done;
		}

		if (Now - StartTime >= TimeoutSeconds)
		{
			const FString Message = FString::Printf(TEXT("FWaitForSessionInviteCountHelper: timed out after %.1f s, expected %d invites, last count %d%s"),
				TimeoutSeconds, ExpectedNum, Num, Result.IsOk() ? TEXT("") : *FString::Printf(TEXT(", error %s"), *Result.GetErrorValue().GetLogString()));
			FAIL_CHECK(TCHAR_TO_UTF8(*Message));
			return EContinuance::Done;
		}

		return EContinuance::ContinueStepping;
	}

private:
	const UE::Online::FAccountId LocalAccountId;
	const int32 ExpectedNum;
	const double TimeoutSeconds;
	double StartTime = -1.0;
};
