// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReadEntriesAroundRankFixture.h"

void ReadEntriesAroundRank_2UsersFixture(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FString& BoardName, const FAccountId& AccountIdA, uint32 Rank, uint32 Limit, TArray<UE::Online::FLeaderboardEntry>& OutLeaderboardEntries)
{
	Services->GetLeaderboardsInterface()->ReadEntriesAroundRank({ AccountIdA, Rank, Limit, BoardName }).OnComplete([Promise, &OutLeaderboardEntries](const TOnlineResult<UE::Online::FReadEntriesAroundRank>& Result) mutable
		{
			// GetOkValue() on an error is a fatal assert: read only on success, then report the outcome.
			CHECK_OP(Result);
			if (Result.IsOk())
			{
				OutLeaderboardEntries = Result.GetOkValue().Entries;
			}
			Promise->SetValue(Result.IsOk());
		});
}

void ReadEntriesAroundRankFixture(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FString& BoardName, const FAccountId& AccountId, uint32 Rank, uint32 Limit, const UE::Online::FOnlineError& InError, TArray<UE::Online::FLeaderboardEntry>& OutLeaderboardEntries)
{
	Services->GetLeaderboardsInterface()->ReadEntriesAroundRank({ AccountId, Rank, Limit, BoardName }).OnComplete([Promise, &OutLeaderboardEntries, InError](const TOnlineResult<UE::Online::FReadEntriesAroundRank>& Result) mutable
		{
			// The expected error must come back: an Ok result used to pass by checking the untouched local array.
			CHECK(Result.IsError());
			if (Result.IsError())
			{
				CHECK(Result.GetErrorValue() == InError);
			}
			else
			{
				// Keep what came back so a caller can see the unexpected entries.
				OutLeaderboardEntries = Result.GetOkValue().Entries;
			}
			Promise->SetValue(true);
		});
}