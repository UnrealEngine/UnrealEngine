// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Online/Achievements.h"
#include "OnlineCatchHelper.h"

namespace UE::Online
{
	inline void CheckAchievementState_Fixture(const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services, const FAccountId& AccountId, const FString& AchievementId, float AchievementProgress)
	{
		FQueryAchievementStates::Params Params{ AccountId };
		// Capture by value: the arguments are references into the caller's step, which can be gone when the query completes.
		// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
		// throw through them and abort the process. A false result ends the test in the async lambda step instead.
		Services->GetAchievementsInterface()->QueryAchievementStates(MoveTemp(Params)).OnComplete(
			[Promise, Services, AccountId, AchievementId, AchievementProgress](const TOnlineResult<UE::Online::FQueryAchievementStates>& Result)
			{
				CHECK_OP(Result);
				FGetAchievementState::Params AchievementParams{ AccountId, AchievementId };
				TOnlineResult<FGetAchievementState> GetAchievementStateResult = Services->GetAchievementsInterface()->GetAchievementState(MoveTemp(AchievementParams));
				CHECK_OP(GetAchievementStateResult);
				bool bResultAsExpected = false;
				if (GetAchievementStateResult.IsOk())
				{
					bResultAsExpected = FMath::IsNearlyEqual(GetAchievementStateResult.GetOkValue().AchievementState.Progress, AchievementProgress);
					CHECK(bResultAsExpected);
				}
				Promise->SetValue(bResultAsExpected);
			});
	}
}
