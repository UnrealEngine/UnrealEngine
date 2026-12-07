// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Online/Stats.h"
#include "OnlineCatchHelper.h"

namespace UE::Online
{

inline void UpdateStats_Fixture(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& AccountId,  const TArray<FUserStats>& UpdateUsersStats)
{
	Services->GetStatsInterface()->UpdateStats({AccountId,  UpdateUsersStats}).OnComplete([Promise=MoveTemp(Promise)](const TOnlineResult<UE::Online::FUpdateStats>& Result) mutable
	{
		// Runs inside an online completion callback: don't REQUIRE here; a false result fails the step in FAsyncLambdaStep::Tick.
		CHECK_OP(Result);
		// Report the outcome so a failed update ends the test here instead of later steps reading stats that were never written.
		Promise->SetValue(Result.IsOk());
	});
}

}
