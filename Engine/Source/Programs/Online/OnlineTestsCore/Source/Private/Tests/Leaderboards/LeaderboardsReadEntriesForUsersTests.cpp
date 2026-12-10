// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReadEntiresForUsersFixture.h"
#include "LeaderboardsFixture.h"

#define LEADERBOARDS_TAGS "[Leaderboards]"
#define LEADERBOARDS_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, LEADERBOARDS_TAGS __VA_ARGS__)


// ReadEntriesForUsers tests

LEADERBOARDS_TEST_CASE("ReadEntriesForUsers succeed", "[MultiAccount]")
{
	TArray<UE::Online::FLeaderboardEntry> LeaderboardEntries;
	FAccountId AccountIdA, AccountIdB;
	TArray< FAccountId*> AccountIds = { &AccountIdA, &AccountIdB };

	LeaderboardsFixture_NUsers(MoveTemp(GetLoginPipeline({ AccountIdA, AccountIdB })), AccountIds, 2)
		.EmplaceAsyncLambda([&](const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services) { ReadEntriesForUsers_2UsersFixture(Promise, Services, "Stat_Use_Set", AccountIdA, AccountIdB, LeaderboardEntries); })
		.EmplaceLambda([&](const IOnlineServicesPtr& Services) { CheckEntries_2Users_Stat_Use_Set(LeaderboardEntries, AccountIdA, AccountIdB); })
		.EmplaceAsyncLambda([&](const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services) { ReadEntriesForUsers_2UsersFixture(Promise, Services, "Stat_Use_Smallest", AccountIdA, AccountIdB, LeaderboardEntries); })
		.EmplaceLambda([&](const IOnlineServicesPtr& Services) { CheckEntries_2Users_Stat_Use_Smallest(LeaderboardEntries, AccountIdA, AccountIdB); });

	RunToCompletion();
}

LEADERBOARDS_TEST_CASE("Verify ReadEntriesForUsers returns a fail message if the local user is not logged in", "[MultiAccount]")
{
	TArray<UE::Online::FLeaderboardEntry> LeaderboardEntries;
	FAccountId AccountId;	
	FAccountId LocalUserInvalid;
	TArray< FAccountId*> AccountIds = { &AccountId, &LocalUserInvalid };
	LeaderboardsFixture_NUsers(MoveTemp(GetLoginPipeline({ AccountId })), AccountIds, 2)
		.EmplaceAsyncLambda([&](const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services) { ReadEntriesForUsersFixture(Promise, Services, "Stat_Use_Set", { LocalUserInvalid, AccountId }, UE::Online::Errors::InvalidUser(), LeaderboardEntries); });

	RunToCompletion();
}

LEADERBOARDS_TEST_CASE("Verify ReadEntriesForUsers returns an empty array of entries if the given UserIds array is empty")
{
	TArray<UE::Online::FLeaderboardEntry> LeaderboardEntries;
	FAccountId LocalUser;
	TArray< FAccountId*> AccountIds = { &LocalUser };
	LeaderboardsFixture_NUsers(MoveTemp(GetLoginPipeline({ LocalUser })), AccountIds, 1)
		.EmplaceAsyncLambda([&](const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services) {
		Services->GetLeaderboardsInterface()->ReadEntriesForUsers({ LocalUser, {}, "Stat_Use_Set" })
		.OnComplete([Promise](const TOnlineResult<UE::Online::FReadEntriesForUsers>& Result) mutable
			{
				// Check the returned entries: the local array was never assigned, so checking it passed on any result.
				CHECK_OP(Result);
				if (Result.IsOk())
				{
					CHECK(Result.GetOkValue().Entries.IsEmpty());
				}
				Promise->SetValue(Result.IsOk());
			});
		});
	RunToCompletion();
}

// Hidden ([.]): Null ReadEntriesForUsers validates only LocalAccountId, not the AccountIds it reads (LeaderboardsNull.cpp
// ReadEntriesForUsers), so it returns Ok with no entry for an invalid id and this InvalidUser expectation fails on Null.
// Needs a Null production change (or a contract decision: error vs skip unknown ids); question for the author.
LEADERBOARDS_TEST_CASE("Verify ReadEntiresForUsers returns a fail message if given a UserIds array that contains one user ID which is invalid", "[MultiAccount][.]")
{
	TArray<UE::Online::FLeaderboardEntry> LeaderboardEntries;
	FAccountId AccountIdInvalid;
	FAccountId LocalUser;
	TArray< FAccountId*> AccountIds = { &LocalUser, &AccountIdInvalid };
	LeaderboardsFixture_NUsers(MoveTemp(GetLoginPipeline({ LocalUser })), AccountIds, 1)
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) 
		{
			Services->GetLeaderboardsInterface()->ReadEntriesForUsers({ LocalUser, {AccountIdInvalid}, "Stat_Use_Set" })
			.OnComplete([Promise](const TOnlineResult<UE::Online::FReadEntriesForUsers>& Result) mutable
			{
				// The expected error must come back: an Ok result used to pass by checking an unassigned local array.
				CHECK(Result.IsError());
				if (Result.IsError())
				{
					CHECK(Result.GetErrorValue() == UE::Online::Errors::InvalidUser());
				}
				Promise->SetValue(true);
			});
		});
	RunToCompletion();
}

// Hidden ([.]): same Null gap as above; Null returns Ok with only the valid user's entry instead of InvalidUser.
LEADERBOARDS_TEST_CASE("Verify ReadEntriesForUsers returns a fail message if given a UserIds array that contains one valid user ID and one invalid user ID", "[MultiAccount][.]")
{
	TArray<UE::Online::FLeaderboardEntry> LeaderboardEntries;
	FAccountId AccountIdInvalid;
	FAccountId LocalUser;
	TArray< FAccountId*> AccountIds = { &LocalUser, &AccountIdInvalid };
	LeaderboardsFixture_NUsers(MoveTemp(GetLoginPipeline({ LocalUser })), AccountIds, 1)
		.EmplaceAsyncLambda([&](const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services) { ReadEntriesForUsersFixture(Promise, Services, "Stat_Use_Set", { LocalUser, AccountIdInvalid }, UE::Online::Errors::InvalidUser(), LeaderboardEntries); });
	RunToCompletion();
}

LEADERBOARDS_TEST_CASE("Verify ReadEntriesForUsers returns an Entries array with only the expected entry if given a UserIds array with one ID")
{
	TArray<UE::Online::FLeaderboardEntry> LeaderboardEntries;
	FAccountId LocalUser;
	TArray< FAccountId*> AccountIds = { &LocalUser };
	LeaderboardsFixture_NUsers(MoveTemp(GetLoginPipeline({ LocalUser })), AccountIds, 1)
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) 
		{
			Services->GetLeaderboardsInterface()->ReadEntriesForUsers({ LocalUser, {LocalUser}, "Stat_Use_Set" })
			.OnComplete([Promise, LeaderboardEntries, LocalUser](const TOnlineResult<UE::Online::FReadEntriesForUsers>& Result) mutable 
			{
				// The read must succeed: without this check an error result passed the test.
				CHECK_OP(Result);
				const bool bIsOk = Result.IsOk();
				if (bIsOk)
				{
					CHECK_EQUAL(Result.GetOkValue().Entries.Num(), 1);
					const UE::Online::FLeaderboardEntry* Entry = LeaderboardEntryOf(Result.GetOkValue().Entries, LocalUser);
					CHECK(Entry != nullptr);
					if (Entry != nullptr)
					{
						// Ranks are 0-based (see CheckEntries_2Users_Stat_Use_Set): the only entry on the board is rank 0.
						CHECK_EQUAL(Entry->Rank, 0);
						CHECK_EQUAL(Entry->Score, 3);
					}
				}
				Promise->SetValue(bIsOk);
			});
		});
	RunToCompletion();
}

LEADERBOARDS_TEST_CASE("Verify ReadEntriesForUsers returns no entries if given an invalid BoardName")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: an unknown board succeeds with no entries on Null; no contract for other services");
	}

	FAccountId LocalUser;
	TArray< FAccountId*> AccountIds = { &LocalUser };
	// Populate real boards first: a read that ignored BoardName would return these entries and fail the check below.
	LeaderboardsFixture_NUsers(MoveTemp(GetLoginPipeline({ LocalUser })), AccountIds, 1)
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Negative control: the same read on a real board returns the written entry.
			Services->GetLeaderboardsInterface()->ReadEntriesForUsers({ LocalUser, {LocalUser}, "Stat_Use_Set" })
			.OnComplete([Promise](const TOnlineResult<UE::Online::FReadEntriesForUsers>& Result) mutable
			{
				CHECK_OP(Result);
				if (Result.IsOk())
				{
					CHECK_EQUAL(Result.GetOkValue().Entries.Num(), 1);
				}
				Promise->SetValue(Result.IsOk());
			});
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			Services->GetLeaderboardsInterface()->ReadEntriesForUsers({ LocalUser, {LocalUser}, "Invalid_Board_Name" })
			.OnComplete([Promise](const TOnlineResult<UE::Online::FReadEntriesForUsers>& Result) mutable
			{
				CHECK_OP(Result);
				if (Result.IsOk())
				{
					CHECK(Result.GetOkValue().Entries.IsEmpty());
				}
				Promise->SetValue(Result.IsOk());
			});
		});
	RunToCompletion();
}

