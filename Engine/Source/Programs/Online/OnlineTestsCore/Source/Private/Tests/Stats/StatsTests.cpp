// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/Identity/IdentityGetLoginByUserId.h"
#include "Helpers/Stats/UpdateStatsHelper.h"
#include "Misc/ConfigCacheIni.h"
#include "Online/Stats.h"
#include "Online/StatsCommon.h"

#define STATS_TAGS "[Stats]"
#define STATS_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, STATS_TAGS __VA_ARGS__)

FTestPipeline&& StatsFixture_1User_With_InitialRandomStats(const OnlineTestBase& InOnlineTestBase, FAccountId& AccountId)
{
	return InOnlineTestBase.GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			int64 InitValue = (int64)FMath::RandRange(1, 100);
			TArray<FUserStats> UpdateUsersStats{
				{ AccountId, { { "Stat_Use_Largest", FStatValue(InitValue)}, {"Stat_Use_Smallest", FStatValue(InitValue)}, { "Stat_Use_Sum", FStatValue(InitValue)}, { "Stat_Use_Set", FStatValue(InitValue)}}},
			};
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, UpdateUsersStats);
		});
}

void QueryStats_Fixture(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const FAccountId& TargetAccountId, const TArray<FString>& StatNames, TMap<FString, FStatValue>& OutStats)
{
	Services->GetStatsInterface()->QueryStats({ LocalAccountId, TargetAccountId, StatNames }).OnComplete([Promise=MoveTemp(Promise), &OutStats](const TOnlineResult<FQueryStats>& Result) mutable
	{
		CHECK_OP(Result);
		if (Result.IsOk())
		{
			OutStats = Result.GetOkValue().Stats;
		}
		Promise->SetValue(true);
	});
}

STATS_TEST_CASE("UpdateStats modify method work as expected", "[tmpExcludedStats]")
{
	FAccountId AccountId;
	TMap<FString, FStatValue> InitialStats;
	TMap<FString, FStatValue> UpdatedStats;
	int64 Expected_Stat_Use_Set = (int64)FMath::RandRange(1, 100);

	StatsFixture_1User_With_InitialRandomStats(*this, AccountId)
		.EmplaceAsyncLambda([&AccountId, &InitialStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			QueryStats_Fixture(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Largest", "Stat_Use_Smallest", "Stat_Use_Sum", "Stat_Use_Set" }, InitialStats); 
		})
		.EmplaceAsyncLambda([&AccountId, &InitialStats, &Expected_Stat_Use_Set](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(InitialStats.Contains("Stat_Use_Largest"));
			TArray<FUserStats> UpdateUsersStats{ { AccountId, {
				{"Stat_Use_Largest", FStatValue(InitialStats["Stat_Use_Largest"].GetInt64() - 1)},
				{"Stat_Use_Smallest", FStatValue(InitialStats["Stat_Use_Largest"].GetInt64() + 1)},
				{"Stat_Use_Sum", FStatValue((int64)3)},
				{"Stat_Use_Set", FStatValue(Expected_Stat_Use_Set)}
			}}, };
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, UpdateUsersStats);
		})
		.EmplaceAsyncLambda([&AccountId, &UpdatedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			QueryStats_Fixture(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Largest", "Stat_Use_Smallest", "Stat_Use_Sum", "Stat_Use_Set" }, UpdatedStats);
		})
		.EmplaceLambda([&AccountId, &InitialStats, &UpdatedStats, &Expected_Stat_Use_Set](const IOnlineServicesPtr& Services) {
			REQUIRE(InitialStats.Contains("Stat_Use_Smallest"));
			REQUIRE(InitialStats.Contains("Stat_Use_Sum"));
			REQUIRE(UpdatedStats.Contains("Stat_Use_Largest"));
			REQUIRE(UpdatedStats.Contains("Stat_Use_Smallest"));
			REQUIRE(UpdatedStats.Contains("Stat_Use_Sum"));
			REQUIRE(UpdatedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(UpdatedStats["Stat_Use_Largest"].GetInt64(), InitialStats["Stat_Use_Largest"].GetInt64()); // Setting to smaller value didn't take effect
			CHECK_EQUAL(UpdatedStats["Stat_Use_Smallest"].GetInt64(), InitialStats["Stat_Use_Smallest"].GetInt64());  // Setting to bigger value didn't take effect
			CHECK_EQUAL(UpdatedStats["Stat_Use_Sum"].GetInt64(), InitialStats["Stat_Use_Sum"].GetInt64() + 3);
			CHECK_EQUAL(UpdatedStats["Stat_Use_Set"].GetInt64(), Expected_Stat_Use_Set);
		})
		.EmplaceAsyncLambda([&AccountId, &InitialStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			REQUIRE(InitialStats.Contains("Stat_Use_Largest"));
			REQUIRE(InitialStats.Contains("Stat_Use_Smallest"));
			TArray<FUserStats> UpdateUsersStats{ { AccountId, {
				{"Stat_Use_Largest", FStatValue(InitialStats["Stat_Use_Largest"].GetInt64() + 1)},
				{"Stat_Use_Smallest", FStatValue(InitialStats["Stat_Use_Smallest"].GetInt64() - 1)},
			}}, };
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, UpdateUsersStats);
		})
		.EmplaceAsyncLambda([&AccountId, &UpdatedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			QueryStats_Fixture(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Largest", "Stat_Use_Smallest" }, UpdatedStats);
		})
		.EmplaceLambda([&InitialStats, &UpdatedStats](const IOnlineServicesPtr& Services) {
			REQUIRE(UpdatedStats.Contains("Stat_Use_Largest"));
			REQUIRE(UpdatedStats.Contains("Stat_Use_Smallest"));
			CHECK_EQUAL(UpdatedStats["Stat_Use_Largest"].GetInt64(), InitialStats["Stat_Use_Largest"].GetInt64() + 1); // Setting to bigger value took effect
			CHECK_EQUAL(UpdatedStats["Stat_Use_Smallest"].GetInt64(), InitialStats["Stat_Use_Smallest"].GetInt64() - 1);  // Setting to smaller value took effect
		});

	RunToCompletion();
}

STATS_TEST_CASE("UpdateStats modify different types work as expected", "[tmpExcludedStats]")
{
	FAccountId AccountId;
	TMap<FString, FStatValue> InitialStats;
	TMap<FString, FStatValue> UpdatedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Type_Bool", FStatValue(true)}, {"Stat_Type_Double", FStatValue(9999.999)}}}, });
		})
		.EmplaceAsyncLambda([&AccountId, &InitialStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			QueryStats_Fixture(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Type_Bool", "Stat_Type_Double" }, InitialStats); 
		})
		.EmplaceAsyncLambda([&AccountId, &InitialStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(InitialStats.Contains("Stat_Type_Double"));
			TArray<FUserStats> UpdateUsersStats{ { AccountId, {
				{"Stat_Type_Bool", FStatValue(false)},
				{"Stat_Type_Double", FStatValue(InitialStats["Stat_Type_Double"].GetDouble() - 0.001)},
			}}, };
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, UpdateUsersStats);
		})
		.EmplaceAsyncLambda([&AccountId, &UpdatedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			QueryStats_Fixture(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Type_Bool", "Stat_Type_Double" }, UpdatedStats);
		})
		.EmplaceLambda([&InitialStats, &UpdatedStats](const IOnlineServicesPtr& Services) {
			// TMap operator[] on a missing key is a fatal assert: fail the test instead (TC-14: a service dropped the Bool stat).
			REQUIRE(UpdatedStats.Contains("Stat_Type_Bool"));
			REQUIRE(UpdatedStats.Contains("Stat_Type_Double"));
			CHECK_EQUAL(UpdatedStats["Stat_Type_Bool"].GetBoolean(), false);
			CHECK(FMath::IsNearlyEqual(UpdatedStats["Stat_Type_Double"].GetDouble(), InitialStats["Stat_Type_Double"].GetDouble() - 0.001, UE_DOUBLE_SMALL_NUMBER));
		});

	RunToCompletion();
}

STATS_TEST_CASE("ResetStats works or not implemented", "[tmpExcludedStats]")
{
	FAccountId AccountId;
	TMap<FString, FStatValue> UserStats;
	bool ImplementedStatsReset = false;

	StatsFixture_1User_With_InitialRandomStats(*this, AccountId)
		.EmplaceAsyncLambda([&AccountId, &UserStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			QueryStats_Fixture(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Largest", "Stat_Use_Smallest", "Stat_Use_Sum", "Stat_Use_Set" }, UserStats); 
		})
		.EmplaceLambda([&UserStats](const IOnlineServicesPtr& Services) {
			CHECK(UserStats.Find("Stat_Use_Largest") != nullptr);
			CHECK(UserStats.Find("Stat_Use_Smallest") != nullptr);
			CHECK(UserStats.Find("Stat_Use_Sum") != nullptr);
			CHECK(UserStats.Find("Stat_Use_Set") != nullptr);
		})
		.EmplaceAsyncLambda([&AccountId, &ImplementedStatsReset](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			Services->GetStatsInterface()->ResetStats({AccountId}).OnComplete([Promise=MoveTemp(Promise), &ImplementedStatsReset](const TOnlineResult<FResetStats>& Result) mutable
			{
				CHECK_OP_EQ(Result, Errors::NotImplemented());

				if (Result.IsOk())
				{
					ImplementedStatsReset = true;
				}

				Promise->SetValue(true);
			});
		})
		.EmplaceAsyncLambda([&AccountId, &UserStats, &ImplementedStatsReset](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			if (!ImplementedStatsReset)
			{
				Promise->SetValue(true);
				return;
			}

			QueryStats_Fixture(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Largest", "Stat_Use_Smallest", "Stat_Use_Sum", "Stat_Use_Set" }, UserStats); 
		})
		.EmplaceLambda([&UserStats, &ImplementedStatsReset](const IOnlineServicesPtr& Services) {
			if (!ImplementedStatsReset)
			{
				return;
			}

			TSharedPtr<FStatsCommon> StatsCommon = StaticCastSharedPtr<FStatsCommon>(Services->GetStatsInterface());

			// Unchecked Find() dereference crashes on a missing stat: fail the test instead.
			for (const TCHAR* StatName : { TEXT("Stat_Use_Largest"), TEXT("Stat_Use_Smallest"), TEXT("Stat_Use_Sum"), TEXT("Stat_Use_Set") })
			{
				CAPTURE(StatName);
				REQUIRE(UserStats.Find(StatName) != nullptr);
				REQUIRE(StatsCommon->GetStatDefinition(StatName) != nullptr);
			}
			CHECK(*UserStats.Find("Stat_Use_Largest") == StatsCommon->GetStatDefinition("Stat_Use_Largest")->DefaultValue);
			CHECK(*UserStats.Find("Stat_Use_Smallest") == StatsCommon->GetStatDefinition("Stat_Use_Smallest")->DefaultValue);
			CHECK(*UserStats.Find("Stat_Use_Sum") == StatsCommon->GetStatDefinition("Stat_Use_Sum")->DefaultValue);
			CHECK(*UserStats.Find("Stat_Use_Set") == StatsCommon->GetStatDefinition("Stat_Use_Set")->DefaultValue);
		});

	RunToCompletion();
}

void BatchQueryStats_Fixture(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const TArray<FAccountId>& AccountIds, TArray<FUserStats>& OutUsersStats)
{
	TArray<FString> StatNames = { "Stat_Use_Largest", "Stat_Use_Smallest", "Stat_Use_Sum", "Stat_Use_Set" };
	Services->GetStatsInterface()->BatchQueryStats({ LocalAccountId, AccountIds, StatNames }).OnComplete([Promise=MoveTemp(Promise), &OutUsersStats](const TOnlineResult<UE::Online::FBatchQueryStats>& Result) mutable
	{
		// GetOkValue() on an error is a fatal assert: read only on success, then report the outcome.
		CHECK_OP(Result);
		if (Result.IsOk())
		{
			OutUsersStats = Result.GetOkValue().UsersStats;
		}
		Promise->SetValue(Result.IsOk());
	});
}

int64 StatValueInBatchQueryResult(const TArray<FUserStats>& UsersStats, const FAccountId& AccountId, const FString& StatName)
{
	const FUserStats* UserStats = UsersStats.FindByPredicate([&AccountId](const FUserStats& UserStats) { return UserStats.AccountId == AccountId; });
	if (UserStats)
	{
		if (const FStatValue* StatValue = UserStats->Stats.Find(StatName))
		{
			return StatValue->GetInt64();
		}
	}

	return 0;
}

STATS_TEST_CASE("BatchUpdateAndQuery with 2 users", "[MultiAccount]")
{
	FAccountId AccountIdA, AccountIdB;
	TArray<FUserStats> UpdatedUsersStats;
	int64 Expected_Stat_Use_Set_A = (int64)FMath::RandRange(1, 100);
	int64 Expected_Stat_Use_Set_B = (int64)FMath::RandRange(1, 100);

	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceAsyncLambda([&AccountIdA, &Expected_Stat_Use_Set_A](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			TArray<FUserStats> UpdateUsersStats{
				{ AccountIdA, { { "Stat_Use_Set", FStatValue(Expected_Stat_Use_Set_A) } } },
			};
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, UpdateUsersStats);
		})
		.EmplaceAsyncLambda([&AccountIdB, &Expected_Stat_Use_Set_B](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			TArray<FUserStats> UpdateUsersStats{
				{ AccountIdB, { { "Stat_Use_Set", FStatValue(Expected_Stat_Use_Set_B) } } },
			};
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdB, UpdateUsersStats);
		})
		.EmplaceAsyncLambda([&AccountIdA, &AccountIdB, &UpdatedUsersStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services) {
			BatchQueryStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { AccountIdA, AccountIdB }, UpdatedUsersStats);
		})
		.EmplaceLambda([&AccountIdA, &AccountIdB, &UpdatedUsersStats, &Expected_Stat_Use_Set_A, &Expected_Stat_Use_Set_B](const IOnlineServicesPtr& Services) {
			CHECK_EQUAL(StatValueInBatchQueryResult(UpdatedUsersStats, AccountIdA, "Stat_Use_Set"), Expected_Stat_Use_Set_A);
			CHECK_EQUAL(StatValueInBatchQueryResult(UpdatedUsersStats, AccountIdB, "Stat_Use_Set"), Expected_Stat_Use_Set_B);
		});

	RunToCompletion();
}

// UpdateStats tests
// Every UpdateStats case below asserts Null (FStatsCommon) semantics: stat names from the OnlineTests stat config, the
// in-memory stats cache and Null's error codes. They SKIP on any other service. "Fail message" = the op's error result.
// Not-logged-in / mismatched local user = a Null account id the Null registry never issued (Null has no Logout).
namespace NullStatsUpdateStatsTodoBodies
{
	// A valid Null account id (non-zero handle) that the Null id registry never issued: never logged in.
	FAccountId MakeNeverIssuedNullAccountId(uint32 Handle)
	{
		return FAccountId(UE::Online::EOnlineServices::Null, Handle);
	}

	// Runs UpdateStats and checks it failed with one of AllowedErrors. Completes the step either way so later steps read the stats back.
	void UpdateStatsExpectingError(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const TArray<FUserStats>& UpdateUsersStats, TArray<UE::Online::FOnlineError> AllowedErrors)
	{
		Services->GetStatsInterface()->UpdateStats({ LocalAccountId, UpdateUsersStats }).OnComplete([Promise = MoveTemp(Promise), AllowedErrors = MoveTemp(AllowedErrors)](const TOnlineResult<FUpdateStats>& Result) mutable
		{
			// Runs inside an online completion callback: CHECK only, no REQUIRE.
			CAPTURE(Result);
			CHECK_FALSE(Result.IsOk());
			if (!Result.IsOk())
			{
				const UE::Online::FOnlineError& Error = Result.GetErrorValue();
				CHECK(AllowedErrors.ContainsByPredicate([&Error](const UE::Online::FOnlineError& Allowed) { return Error == Allowed; }));
			}
			Promise->SetValue(true);
		});
	}

	// Runs UpdateStats and accepts any outcome: IStats does not document whether a no-op update succeeds. Callers assert the read-back.
	void UpdateStatsAnyOutcome(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const TArray<FUserStats>& UpdateUsersStats)
	{
		Services->GetStatsInterface()->UpdateStats({ LocalAccountId, UpdateUsersStats }).OnComplete([Promise = MoveTemp(Promise)](const TOnlineResult<FUpdateStats>&) mutable
		{
			Promise->SetValue(true);
		});
	}

	// Queries StatNames of TargetAccountId as LocalAccountId into OutStats; a failed query fails the step.
	void QueryStatsFor(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const FAccountId& TargetAccountId, const TArray<FString>& StatNames, TMap<FString, FStatValue>& OutStats)
	{
		Services->GetStatsInterface()->QueryStats({ LocalAccountId, TargetAccountId, StatNames }).OnComplete([Promise = MoveTemp(Promise), &OutStats](const TOnlineResult<FQueryStats>& Result) mutable
		{
			CHECK_OP(Result);
			if (Result.IsOk())
			{
				OutStats = Result.GetOkValue().Stats;
			}
			Promise->SetValue(Result.IsOk());
		});
	}

	// Copies the cached stats of AccountId into OutStats; returns false if the cache has no entry for that user.
	bool GetCachedStatsOf(const IOnlineServicesPtr& Services, const FAccountId& AccountId, TMap<FString, FStatValue>& OutStats)
	{
		TOnlineResult<FGetCachedStats> Result = Services->GetStatsInterface()->GetCachedStats({});
		REQUIRE_OP(Result);
		const FUserStats* UserStats = Result.GetOkValue().UsersStats.FindByPredicate([&AccountId](const FUserStats& Entry) { return Entry.AccountId == AccountId; });
		if (!UserStats)
		{
			return false;
		}
		OutStats = UserStats->Stats;
		return true;
	}

	int32 NumCachedStatsUsers(const IOnlineServicesPtr& Services)
	{
		TOnlineResult<FGetCachedStats> Result = Services->GetStatsInterface()->GetCachedStats({});
		REQUIRE_OP(Result);
		return Result.GetOkValue().UsersStats.Num();
	}

	// True if the cache has no value for StatName for AccountId (no entry for the user, or an entry without that stat).
	bool CacheHasNoStat(const IOnlineServicesPtr& Services, const FAccountId& AccountId, const FString& StatName)
	{
		TMap<FString, FStatValue> CachedStats;
		return !GetCachedStatsOf(Services, AccountId, CachedStats) || !CachedStats.Contains(StatName);
	}
}

STATS_TEST_CASE("Verify UpdateStats returns a fail message if the local user is not logged in, and makes no changes to any users' stats")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: never-issued Null account id, InvalidUser code (Null convention) and in-memory stats cache"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	const FAccountId NotLoggedInAccountId = MakeNeverIssuedNullAccountId(0x00FFFFF0);
	int32 NumCachedUsersBefore = -1;

	// No login step: nobody is logged in.
	GetPipeline()
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE_FALSE(Services->GetAuthInterface()->IsLoggedIn(NotLoggedInAccountId));
			NumCachedUsersBefore = NumCachedStatsUsers(Services);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStatsExpectingError(MoveTemp(Promise), Services, NotLoggedInAccountId, { { NotLoggedInAccountId, { { "Stat_Use_Set", FStatValue((int64)42) } } } }, { Errors::InvalidUser() });
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			TMap<FString, FStatValue> CachedStats;
			CHECK_FALSE(GetCachedStatsOf(Services, NotLoggedInAccountId, CachedStats));
			CHECK(NumCachedStatsUsers(Services) == NumCachedUsersBefore);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify UpdateStats returns a fail message of the given local user ID does not match the actual local user ID, and makes no changes to any users' stats")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: never-issued Null account id, InvalidUser code (Null convention) and in-memory stats cache"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	// On Null a mismatched local user reduces to 'not logged in': the op has a single IsLoggedIn check (StatsCommon.cpp:236-239),
	// and Null has no Logout (UE-421291), so an issued-but-logged-out id cannot be built. The control below proves the same update
	// succeeds with the real local user A.
	FAccountId AccountIdA;
	const FAccountId MismatchedLocalAccountId = MakeNeverIssuedNullAccountId(0x00FFFFF1);
	const int64 SeededSet = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> QueriedStats;
	TMap<FString, FStatValue> ControlStats;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			REQUIRE_FALSE(Services->GetAuthInterface()->IsLoggedIn(MismatchedLocalAccountId));
			// Logged-in user A is the target; the local user id is not A's.
			UpdateStatsExpectingError(MoveTemp(Promise), Services, MismatchedLocalAccountId, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet + 100) } } } }, { Errors::InvalidUser() });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), SeededSet);
			TMap<FString, FStatValue> CachedStats;
			CHECK_FALSE(GetCachedStatsOf(Services, MismatchedLocalAccountId, CachedStats));
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Control: the same update with the real local user A succeeds.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet + 100) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set" }, ControlStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(ControlStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(ControlStats["Stat_Use_Set"].GetInt64(), SeededSet + 100);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify UpdateStats makes no changes to any users' stats if given an empty UserStats array")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and in-memory stats cache"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;
	const int64 SeededSet = (int64)FMath::RandRange(1, 100);
	const int64 SeededSum = (int64)FMath::RandRange(1, 100);
	int32 NumCachedUsersBefore = -1;
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet) }, { "Stat_Use_Sum", FStatValue(SeededSum) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			NumCachedUsersBefore = NumCachedStatsUsers(Services);
			UpdateStatsAnyOutcome(MoveTemp(Promise), Services, AccountIdA, {});
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set", "Stat_Use_Sum" }, QueriedStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStats.Contains("Stat_Use_Sum"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), SeededSet);
			CHECK_EQUAL(QueriedStats["Stat_Use_Sum"].GetInt64(), SeededSum);
			CHECK(NumCachedStatsUsers(Services) == NumCachedUsersBefore);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify UpdateStats makes no changes to a user's stats if given a UserStats array that contains their user ID but the respective inner stats array is empty")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and in-memory stats cache"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;
	const int64 SeededSet = (int64)FMath::RandRange(1, 100);
	const int64 SeededSum = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet) }, { "Stat_Use_Sum", FStatValue(SeededSum) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			FUserStats EmptyUserStats;
			EmptyUserStats.AccountId = AccountIdA; // inner Stats map left empty
			UpdateStatsAnyOutcome(MoveTemp(Promise), Services, AccountIdA, { EmptyUserStats });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set", "Stat_Use_Sum" }, QueriedStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStats.Contains("Stat_Use_Sum"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), SeededSet);
			CHECK_EQUAL(QueriedStats["Stat_Use_Sum"].GetInt64(), SeededSum);
		});

	RunToCompletion();
}

// Hidden (Null bug): FStatsCommon::UpdateStats_Implementation, StatsCommon.cpp:244-251, never validates the target
// account ids: it adds a cache entry for any id (even an invalid one) and completes Ok. Error code is undocumented in IStats:
// InvalidUser or InvalidParams accepted (as the Presence invalid-id cases do). Unhide (drop [.]) when the op rejects invalid ids.
// Open contract question for the IStats owner; UE-421736.
STATS_TEST_CASE("Verify UpdateStats returns a fail message if given a UserStats array that contains an invalid user ID", "[.][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: error for an invalid target id is undocumented; Null stat config and in-memory stats cache"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;
	const FAccountId InvalidAccountId; // default-constructed: IsValid() is false

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStatsExpectingError(MoveTemp(Promise), Services, AccountIdA, { { InvalidAccountId, { { "Stat_Use_Set", FStatValue((int64)42) } } } }, { Errors::InvalidUser(), Errors::InvalidParams() });
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			TMap<FString, FStatValue> CachedStats;
			CHECK_FALSE(GetCachedStatsOf(Services, InvalidAccountId, CachedStats));
		});

	RunToCompletion();
}

// Hidden: same Null bug as above (StatsCommon.cpp:244-251); the op also applies the valid user's entry before reaching the
// invalid one and completes Ok (StatsCommon.cpp:307), so the valid user's stat changes.
// Open contract question for the IStats owner; UE-421736.
STATS_TEST_CASE("Verify UpdateStats returns a fail message if given a UserStats array that contains one valid user ID and one invalid user ID, and does not update the valid user's stats", "[.][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: error for an invalid target id is undocumented; Null stat config and in-memory stats cache"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;
	const FAccountId InvalidAccountId; // default-constructed: IsValid() is false
	const int64 SeededSet = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStatsExpectingError(MoveTemp(Promise), Services, AccountIdA, {
				{ AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet + 100) } } },
				{ InvalidAccountId, { { "Stat_Use_Set", FStatValue((int64)42) } } },
			}, { Errors::InvalidUser(), Errors::InvalidParams() });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), SeededSet);
			TMap<FString, FStatValue> CachedStats;
			CHECK_FALSE(GetCachedStatsOf(Services, InvalidAccountId, CachedStats));
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify UpdateStats updates a user's stats if given two stats to update")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Set/Sum stat behaviour only verified on Null"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;
	const int64 NewSet = (int64)FMath::RandRange(1, 100);
	const int64 SumDelta = (int64)FMath::RandRange(1, 100);
	const int64 SeededSum = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> InitialStats;
	TMap<FString, FStatValue> UpdatedStats;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Seed Stat_Use_Sum so the update below runs the Sum branch, not the first-write path.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Sum", FStatValue(SeededSum) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set", "Stat_Use_Sum" }, InitialStats);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(NewSet) }, { "Stat_Use_Sum", FStatValue(SumDelta) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set", "Stat_Use_Sum" }, UpdatedStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(InitialStats.Contains("Stat_Use_Sum"));
			REQUIRE(UpdatedStats.Contains("Stat_Use_Set"));
			REQUIRE(UpdatedStats.Contains("Stat_Use_Sum"));
			CHECK_EQUAL(InitialStats["Stat_Use_Sum"].GetInt64(), SeededSum); // Seed landed, so the Sum branch is exercised
			CHECK_EQUAL(UpdatedStats["Stat_Use_Set"].GetInt64(), NewSet);
			CHECK_EQUAL(UpdatedStats["Stat_Use_Sum"].GetInt64(), InitialStats["Stat_Use_Sum"].GetInt64() + SumDelta);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify UpdateStats updates a user's stats if given a stat with the same value they already have, but the value does not change")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Set/Largest stat behaviour only verified on Null"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;
	const int64 SeededSet = (int64)FMath::RandRange(1, 100);
	const int64 SeededLargest = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet) }, { "Stat_Use_Largest", FStatValue(SeededLargest) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Same values again: the op succeeds and the values stay as they were.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet) }, { "Stat_Use_Largest", FStatValue(SeededLargest) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set", "Stat_Use_Largest" }, QueriedStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStats.Contains("Stat_Use_Largest"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), SeededSet);
			CHECK_EQUAL(QueriedStats["Stat_Use_Largest"].GetInt64(), SeededLargest);
		});

	RunToCompletion();
}

// Hidden (Null bug; same root cause as the TriggerEvent unknown-stat case of UE-421206): FStatsCommon::UpdateStats_Implementation,
// StatsCommon.cpp:256, skips stats with no definition and completes Ok (StatsCommon.cpp:307) instead of failing. InvalidParams as
// the hidden TriggerEvent case in StatsCacheEventTests.cpp expects; IStats does not document the code. Unhide (drop [.]) when fixed.
// Tracked: UE-421736 (same unknown-stat path as UE-421206, FStatsCommon::UpdateStats_Implementation).
STATS_TEST_CASE("Verify UpdateStats returns a fail message if given an invalid stat", "[.][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and error code"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStatsExpectingError(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Not_Configured", FStatValue((int64)1) } } } }, { Errors::InvalidParams() });
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			CHECK(CacheHasNoStat(Services, AccountIdA, TEXT("Stat_Not_Configured")));
		});

	RunToCompletion();
}

// Hidden: same Null bug as above (StatsCommon.cpp:256 skips the unknown stat); the valid stat is still applied and the op completes Ok.
// Tracked: UE-421736 (same unknown-stat path as UE-421206, FStatsCommon::UpdateStats_Implementation).
STATS_TEST_CASE("Verify UpdateState returns a fail message if given one valid stat and one invalid stat for a user, and makes no changes", "[.][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and error code"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA;
	const int64 SeededSet = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountIdA })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStatsExpectingError(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSet + 100) }, { "Stat_Not_Configured", FStatValue((int64)1) } } } }, { Errors::InvalidParams() });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), SeededSet);
			CHECK(CacheHasNoStat(Services, AccountIdA, TEXT("Stat_Not_Configured")));
		});

	RunToCompletion();
}

// Hidden: same Null bug as above (StatsCommon.cpp:256 skips the unknown stat); user A's valid stat is still applied and the op completes Ok.
// Tracked: UE-421736 (same unknown-stat path as UE-421206, FStatsCommon::UpdateStats_Implementation).
STATS_TEST_CASE("Verify UpdateStats returns a fail message if given a valid stat for one user and an invalid stat for another user, and makes no changes to either user's stats", "[.][MultiAccount][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config, error code and updating another user's stats"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA, AccountIdB;
	const int64 SeededSetA = (int64)FMath::RandRange(1, 100);
	const int64 SeededSetB = SeededSetA + 1;
	TMap<FString, FStatValue> QueriedStatsA;
	TMap<FString, FStatValue> QueriedStatsB;

	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSetA) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdB, { { AccountIdB, { { "Stat_Use_Set", FStatValue(SeededSetB) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStatsExpectingError(MoveTemp(Promise), Services, AccountIdA, {
				{ AccountIdA, { { "Stat_Use_Set", FStatValue(SeededSetA + 100) } } },
				{ AccountIdB, { { "Stat_Not_Configured", FStatValue((int64)1) } } },
			}, { Errors::InvalidParams() });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set" }, QueriedStatsA);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdB, AccountIdB, { "Stat_Use_Set" }, QueriedStatsB);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStatsA.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStatsB.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStatsA["Stat_Use_Set"].GetInt64(), SeededSetA);
			CHECK_EQUAL(QueriedStatsB["Stat_Use_Set"].GetInt64(), SeededSetB);
			CHECK(CacheHasNoStat(Services, AccountIdB, TEXT("Stat_Not_Configured")));
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify UpdateStats updates the correct stats if given one stat for one user and a different stat for another user", "[MultiAccount]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: writing another user's stats only verified on Null"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA, AccountIdB;
	const int64 NewSetA = (int64)FMath::RandRange(1, 100);
	const int64 SumDeltaB = (int64)FMath::RandRange(1, 100);
	const int64 SeededSumB = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> InitialStatsA, InitialStatsB, UpdatedStatsA, UpdatedStatsB;
	const TArray<FString> StatNames = { "Stat_Use_Set", "Stat_Use_Sum" };

	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Seed B's Stat_Use_Sum so the update below runs the Sum branch, not the first-write path.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdB, { { AccountIdB, { { "Stat_Use_Sum", FStatValue(SeededSumB) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, StatNames, InitialStatsA);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdB, AccountIdB, StatNames, InitialStatsB);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// One call by A: Stat_Use_Set for A, Stat_Use_Sum for B.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, {
				{ AccountIdA, { { "Stat_Use_Set", FStatValue(NewSetA) } } },
				{ AccountIdB, { { "Stat_Use_Sum", FStatValue(SumDeltaB) } } },
			});
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, StatNames, UpdatedStatsA);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdB, AccountIdB, StatNames, UpdatedStatsB);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			for (const FString& StatName : StatNames)
			{
				CAPTURE(StatName);
				REQUIRE(InitialStatsA.Contains(StatName));
				REQUIRE(InitialStatsB.Contains(StatName));
				REQUIRE(UpdatedStatsA.Contains(StatName));
				REQUIRE(UpdatedStatsB.Contains(StatName));
			}
			CHECK_EQUAL(InitialStatsB["Stat_Use_Sum"].GetInt64(), SeededSumB); // Seed landed, so the Sum branch is exercised
			CHECK_EQUAL(UpdatedStatsA["Stat_Use_Set"].GetInt64(), NewSetA);
			CHECK_EQUAL(UpdatedStatsA["Stat_Use_Sum"].GetInt64(), InitialStatsA["Stat_Use_Sum"].GetInt64()); // A's other stat untouched
			CHECK_EQUAL(UpdatedStatsB["Stat_Use_Sum"].GetInt64(), InitialStatsB["Stat_Use_Sum"].GetInt64() + SumDeltaB);
			CHECK_EQUAL(UpdatedStatsB["Stat_Use_Set"].GetInt64(), InitialStatsB["Stat_Use_Set"].GetInt64()); // B's other stat untouched
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify UpdateStats updates the stats to correct values if given one value for one user and a different value for the same stat of another user", "[MultiAccount]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: writing another user's stats only verified on Null"); }
	using namespace NullStatsUpdateStatsTodoBodies;

	FAccountId AccountIdA, AccountIdB;
	const int64 NewSetA = (int64)FMath::RandRange(1, 100);
	const int64 NewSetB = NewSetA + 1;
	TMap<FString, FStatValue> QueriedStatsA, QueriedStatsB;

	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// One call by A: different values of Stat_Use_Set for A and B.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, {
				{ AccountIdA, { { "Stat_Use_Set", FStatValue(NewSetA) } } },
				{ AccountIdB, { { "Stat_Use_Set", FStatValue(NewSetB) } } },
			});
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set" }, QueriedStatsA);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsFor(MoveTemp(Promise), Services, AccountIdB, AccountIdB, { "Stat_Use_Set" }, QueriedStatsB);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStatsA.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStatsB.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStatsA["Stat_Use_Set"].GetInt64(), NewSetA);
			CHECK_EQUAL(QueriedStatsB["Stat_Use_Set"].GetInt64(), NewSetB);
		});

	RunToCompletion();
}

// Helpers for the QueryStats and ResetStats cases below.
// "Fail message" in the case names is checked as the error the op returns. Every case uses the Null stat config ids
// (OnlineTests DefaultEngine.ini [OnlineServices.Stats]) and Null error codes, so each SKIPs on other services.
// InvalidUser for a local user that is not logged in is the FStatsCommon check (StatsCommon.cpp:93-95, :170-172) and the
// convention other OnlineTestsCore suites already pin (Achievements, Leaderboards); IStats does not document error codes.
namespace NullStatsQueryStatsResetStatsTodoBodies
{
	// A valid Null account id (non-zero handle) that the Null id registry never issued: not logged in, no stats.
	// Pass distinct handles for distinct unknown users. Only meaningful on Null (callers SKIP elsewhere).
	// Call it qualified: PresenceTests.cpp has a file-static function of the same name, which unity builds make ambiguous.
	FAccountId MakeUnknownNullAccountId(uint32 Handle)
	{
		return FAccountId(UE::Online::EOnlineServices::Null, Handle);
	}

	// Runs QueryStats and copies the returned map on success; fails the step if the query fails.
	void QueryStatsExpectOk(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const FAccountId& TargetAccountId, const TArray<FString>& StatNames, TMap<FString, FStatValue>& OutStats)
	{
		Services->GetStatsInterface()->QueryStats({ LocalAccountId, TargetAccountId, StatNames }).OnComplete([Promise = MoveTemp(Promise), &OutStats](const TOnlineResult<FQueryStats>& Result) mutable
		{
			CHECK_OP(Result);
			if (Result.IsOk())
			{
				OutStats = Result.GetOkValue().Stats;
			}
			Promise->SetValue(Result.IsOk());
		});
	}

	// Runs QueryStats and checks it fails with one of the allowed errors.
	void QueryStatsExpectError(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const FAccountId& TargetAccountId, const TArray<FString>& StatNames, std::initializer_list<UE::Online::FOnlineError> AllowedErrors)
	{
		TArray<UE::Online::FOnlineError> Allowed(AllowedErrors);
		Services->GetStatsInterface()->QueryStats({ LocalAccountId, TargetAccountId, StatNames }).OnComplete([Promise = MoveTemp(Promise), Allowed = MoveTemp(Allowed)](const TOnlineResult<FQueryStats>& Result) mutable
		{
			// Runs inside an online completion callback: CHECK, don't REQUIRE.
			CAPTURE(Result);
			CHECK_FALSE(Result.IsOk());
			if (!Result.IsOk())
			{
				CHECK(Allowed.Contains(Result.GetErrorValue()));
			}
			Promise->SetValue(true);
		});
	}
}

// QueryStats tests
STATS_TEST_CASE("Verify QueryStats returns a fail message if the local user is not logged in")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: unissued Null account id and InvalidUser error code"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	const FAccountId NotLoggedInAccountId = NullStatsQueryStatsResetStatsTodoBodies::MakeUnknownNullAccountId(0x00FFFFFB);

	// No login step: nobody is logged in.
	GetPipeline()
		.EmplaceLambda([&NotLoggedInAccountId](const IOnlineServicesPtr& Services)
		{
			REQUIRE_FALSE(Services->GetAuthInterface()->IsLoggedIn(NotLoggedInAccountId));
		})
		.EmplaceAsyncLambda([&NotLoggedInAccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectError(MoveTemp(Promise), Services, NotLoggedInAccountId, NotLoggedInAccountId, { "Stat_Use_Set" }, { Errors::InvalidUser() });
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify QueryStats returns a fail message if the given local user ID does not match the actual local user ID")
{
	// On Null a mismatched local user reduces to 'not logged in' (single IsLoggedIn check; Null has no Logout, UE-421291).
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: unissued Null account id, Null stat config and InvalidUser error code"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;
	const FAccountId OtherLocalAccountId = NullStatsQueryStatsResetStatsTodoBodies::MakeUnknownNullAccountId(0x00FFFFFA);
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100); // never the config default (0)
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId, &ExpectedSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) } } } });
		})
		.EmplaceLambda([&OtherLocalAccountId](const IOnlineServicesPtr& Services)
		{
			REQUIRE_FALSE(Services->GetAuthInterface()->IsLoggedIn(OtherLocalAccountId));
		})
		.EmplaceAsyncLambda([&AccountId, &OtherLocalAccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Local user id is not the logged-in user; target is the logged-in user, who has stats.
			QueryStatsExpectError(MoveTemp(Promise), Services, OtherLocalAccountId, AccountId, { "Stat_Use_Set" }, { Errors::InvalidUser() });
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Control: the same query with the real local user succeeds, so the error above comes from the local user id.
			QueryStatsExpectOk(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&QueriedStats, &ExpectedSet](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), ExpectedSet);
		});

	RunToCompletion();
}

// Hidden: FStatsCommon::QueryStats checks only the local user (StatsCommon.cpp:93); for any target it reads the cache and
// ReadStatsFromCache (StatsCommon.cpp:328-330) fills config defaults, so an invalid target completes Ok with default values.
// InvalidUser or InvalidParams is accepted. Open contract question for the IStats owner; UE-421736.
STATS_TEST_CASE("Verify QueryStats returns a fail message if given an invalid target user ID", "[.][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and error code"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;
	const FAccountId InvalidTargetAccountId; // default-constructed: handle 0, IsValid() is false

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)FMath::RandRange(1, 100)) } } } });
		})
		.EmplaceAsyncLambda([&AccountId, &InvalidTargetAccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectError(MoveTemp(Promise), Services, AccountId, InvalidTargetAccountId, { "Stat_Use_Set" }, { Errors::InvalidUser(), Errors::InvalidParams() });
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify QueryStats returns an empty map if given an empty StatNames array")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config ids"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// The user has stats, so an empty result comes from the empty StatNames, not from missing stats.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)FMath::RandRange(1, 100)) }, { "Stat_Type_Bool", FStatValue(false) } } } });
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Sentinel: replaced only if the query succeeds and returns its map, so Num() == 0 below proves the returned map is empty.
			QueriedStats.Add(TEXT("Sentinel_Overwritten_By_Query"), FStatValue((int64)-1));
			QueryStatsExpectOk(MoveTemp(Promise), Services, AccountId, AccountId, {}, QueriedStats);
		})
		.EmplaceLambda([&QueriedStats](const IOnlineServicesPtr& Services)
		{
			CHECK(QueriedStats.Num() == 0);
		});

	RunToCompletion();
}

// Hidden: ReadStatsFromCache (StatsCommon.cpp:336-339) only logs a warning for a stat name with no definition and QueryStats
// completes Ok without it. InvalidParams is expected, as the hidden TriggerEvent case in StatsCacheEventTests.cpp expects;
// IStats::QueryStats does not document it. Open contract question for the IStats owner; UE-421736.
STATS_TEST_CASE("Verify QueryStats returns a fail message if given a StatNames array with an invalid stat", "[.][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and error code"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)FMath::RandRange(1, 100)) } } } });
		})
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectError(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Not_Configured" }, { Errors::InvalidParams() });
		});

	RunToCompletion();
}

// Hidden: same Null gap as the case above (StatsCommon.cpp:336-339): Ok with only the valid stat in the map.
// Open contract question for the IStats owner; UE-421736.
STATS_TEST_CASE("Verify QueryStats returns a fail message if given a StatNames array with one valid stat and one invalid stat", "[.][NullBug_StatsNoParamCheck]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and error code"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)FMath::RandRange(1, 100)) } } } });
		})
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectError(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Set", "Stat_Not_Configured" }, { Errors::InvalidParams() });
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify QueryStats returns a map with the correct stat and value if given a StatNames array with one valid stat")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config ids"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100); // never the config default (0)
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId, &ExpectedSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) }, { "Stat_Type_Bool", FStatValue(false) } } } });
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectOk(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&QueriedStats, &ExpectedSet](const IOnlineServicesPtr& Services)
		{
			// Only the requested stat, although the user has two.
			CHECK(QueriedStats.Num() == 1);
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), ExpectedSet);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify QueryStats returns a map with the correct stats and values if given a StatNames array with multiple valid stats")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config ids"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100); // never the config default (0)
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId, &ExpectedSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Stat_Type_Bool config default is true: set false so a default can't pass as the updated value.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) }, { "Stat_Type_Bool", FStatValue(false) } } } });
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectOk(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Set", "Stat_Type_Bool" }, QueriedStats);
		})
		.EmplaceLambda([&QueriedStats, &ExpectedSet](const IOnlineServicesPtr& Services)
		{
			CHECK(QueriedStats.Num() == 2);
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStats.Contains("Stat_Type_Bool"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), ExpectedSet);
			// Whole-variant compare: GetBoolean() on a wrong-typed stat returns false and would pass.
			CHECK(QueriedStats["Stat_Type_Bool"] == FStatValue(false));
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify QueryStats returns the correct stat values for the target user if there is another user with different values for the same stats", "[MultiAccount]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config ids"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountIdA, AccountIdB;
	const int64 ExpectedSetA = (int64)FMath::RandRange(1, 100);
	const int64 ExpectedSetB = ExpectedSetA + 1; // always differs from A
	// Stat_Type_Double (ModifyMethod=Smallest) config default is 9999.999: B's value is below it, so a default can't pass.
	const double ExpectedDoubleB = 100.0 + (double)FMath::RandRange(1, 100) + 0.25;
	TMap<FString, FStatValue> QueriedStatsA;
	TMap<FString, FStatValue> QueriedStatsB;

	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceAsyncLambda([&AccountIdA, &ExpectedSetA](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(ExpectedSetA) }, { "Stat_Type_Bool", FStatValue(false) } } } });
		})
		.EmplaceAsyncLambda([&AccountIdB, &ExpectedSetB, &ExpectedDoubleB](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdB, { { AccountIdB, { { "Stat_Use_Set", FStatValue(ExpectedSetB) }, { "Stat_Type_Bool", FStatValue(true) }, { "Stat_Type_Double", FStatValue(ExpectedDoubleB) } } } });
		})
		.EmplaceAsyncLambda([&AccountIdA, &AccountIdB, &QueriedStatsB](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// A queries B: the target's values, not the local user's.
			QueryStatsExpectOk(MoveTemp(Promise), Services, AccountIdA, AccountIdB, { "Stat_Use_Set", "Stat_Type_Bool", "Stat_Type_Double" }, QueriedStatsB);
		})
		.EmplaceAsyncLambda([&AccountIdA, &QueriedStatsA](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectOk(MoveTemp(Promise), Services, AccountIdA, AccountIdA, { "Stat_Use_Set", "Stat_Type_Bool" }, QueriedStatsA);
		})
		.EmplaceLambda([&QueriedStatsA, &QueriedStatsB, &ExpectedSetA, &ExpectedSetB, &ExpectedDoubleB](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStatsA.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStatsA.Contains("Stat_Type_Bool"));
			REQUIRE(QueriedStatsB.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStatsB.Contains("Stat_Type_Bool"));
			REQUIRE(QueriedStatsB.Contains("Stat_Type_Double"));
			CHECK_EQUAL(QueriedStatsA["Stat_Use_Set"].GetInt64(), ExpectedSetA);
			// Whole-variant compares: GetBoolean() on a wrong-typed stat returns false and would pass.
			CHECK(QueriedStatsA["Stat_Type_Bool"] == FStatValue(false));
			CHECK_EQUAL(QueriedStatsB["Stat_Use_Set"].GetInt64(), ExpectedSetB);
			CHECK(FMath::IsNearlyEqual(QueriedStatsB["Stat_Type_Double"].GetDouble(), ExpectedDoubleB, UE_DOUBLE_SMALL_NUMBER));
			// B's bool equals the config default (true): it only shows B's value differs from A's, not that B's update landed.
			CHECK(QueriedStatsB["Stat_Type_Bool"] == FStatValue(true));
		});

	RunToCompletion();
}

// BatchQueryStats tests
// Every case below asserts Null (FStatsCommon) semantics: config stat ids, InvalidUser for a local user that is not logged in,
// and an in-memory stats cache that starts empty per case. They SKIP on any other service.
// IStats documents no error for an invalid target id or an unknown stat name, and FStatsCommon::BatchQueryStats
// (StatsCommon.cpp:136-163) validates neither. Those cases are hidden Null bug pins tagged NULLBUG_STATS_NO_PARAM_CHECK_TAG
// that expect InvalidParams (open contract question for the IStats owner; UE-421736).
// Known Null bug shared by all Stats ops in this file: run the hidden pins with '[Null][NullBug_StatsNoParamCheck]'.
#ifndef NULLBUG_STATS_NO_PARAM_CHECK_TAG
#define NULLBUG_STATS_NO_PARAM_CHECK_TAG "[NullBug_StatsNoParamCheck]"
#endif
namespace NullStatsBatchQueryStatsTodoBodies
{
	using FBatchQueryOutcome = TOptional<TOnlineResult<FBatchQueryStats>>;

	// True if the result failed with one of the given errors.
	bool FailedWithOneOf(const TOnlineResult<FBatchQueryStats>& Result, std::initializer_list<UE::Online::FOnlineError> Errors)
	{
		if (Result.IsError())
		{
			for (const UE::Online::FOnlineError& Error : Errors)
			{
				if (Result.GetErrorValue() == Error)
				{
					return true;
				}
			}
		}
		return false;
	}

	// A valid Null account id (non-zero handle) that the Null id registry never issued. Null only (callers SKIP elsewhere).
	FAccountId MakeNeverIssuedNullAccountId(uint32 Handle)
	{
		return FAccountId(UE::Online::EOnlineServices::Null, Handle);
	}

	// Runs BatchQueryStats and stores the result; assertions go in a later step, not in the completion callback.
	void RunBatchQuery(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& LocalAccountId, const TArray<FAccountId>& TargetAccountIds, const TArray<FString>& StatNames, FBatchQueryOutcome& OutOutcome)
	{
		Services->GetStatsInterface()->BatchQueryStats({ LocalAccountId, TargetAccountIds, StatNames }).OnComplete([Promise = MoveTemp(Promise), &OutOutcome](const TOnlineResult<FBatchQueryStats>& Result) mutable
		{
			OutOutcome.Emplace(Result);
			Promise->SetValue(true);
		});
	}

	int32 NumEntriesFor(const TArray<FUserStats>& UsersStats, const FAccountId& AccountId)
	{
		return UsersStats.FilterByPredicate([&AccountId](const FUserStats& Entry) { return Entry.AccountId == AccountId; }).Num();
	}

	const FUserStats* FindEntryFor(const TArray<FUserStats>& UsersStats, const FAccountId& AccountId)
	{
		return UsersStats.FindByPredicate([&AccountId](const FUserStats& Entry) { return Entry.AccountId == AccountId; });
	}
}

STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if the local user is not logged in")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: never-issued Null account id and InvalidUser from FStatsCommon"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	const FAccountId NotLoggedInAccountId = MakeNeverIssuedNullAccountId(0x00FFFFF0);
	FBatchQueryOutcome Outcome;

	GetPipeline()
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, NotLoggedInAccountId, { NotLoggedInAccountId }, { "Stat_Use_Set" }, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			CHECK_OP_ERROR(Result, Errors::InvalidUser());
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if the given local user ID does not match the actual local user ID")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: never-issued Null account id and InvalidUser from FStatsCommon"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	// On Null a mismatched local user reduces to 'not logged in': BatchQueryStats has a single IsLoggedIn check
	// (StatsCommon.cpp:140) and Null has no Logout (UE-421291), so an issued-but-logged-out id can't be built. This case
	// additionally proves the same query succeeds with the real local user (second query).
	FAccountId AccountId;
	const FAccountId MismatchedAccountId = MakeNeverIssuedNullAccountId(0x00FFFFF1);
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100);
	FBatchQueryOutcome MismatchedOutcome, ValidOutcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, MismatchedAccountId, { AccountId }, { "Stat_Use_Set" }, MismatchedOutcome);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Same query with the real local user: shows the failure above is down to the local user id alone.
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId }, { "Stat_Use_Set" }, ValidOutcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(MismatchedOutcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Mismatched = MismatchedOutcome.GetValue();
			CHECK_OP_ERROR(Mismatched, Errors::InvalidUser());

			REQUIRE(ValidOutcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Valid = ValidOutcome.GetValue();
			REQUIRE_OP(Valid);
			const TArray<FUserStats>& UsersStats = Valid.GetOkValue().UsersStats;
			CHECK(UsersStats.Num() == 1);
			CHECK(NumEntriesFor(UsersStats, AccountId) == 1);
			const FUserStats* Entry = FindEntryFor(UsersStats, AccountId);
			REQUIRE(Entry != nullptr);
			REQUIRE(Entry->Stats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(Entry->Stats["Stat_Use_Set"].GetInt64(), ExpectedSet);
		});

	RunToCompletion();
}

// Hidden: Null gap, FStatsCommon::BatchQueryStats validates only the local user (StatsCommon.cpp:140) and returns Ok with
// config defaults for an invalid target (StatsCommon.cpp:150-156). Open contract question for the IStats owner; UE-421736.
STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a TargetUserIds array with one invalid target user ID", "[.]" NULLBUG_STATS_NO_PARAM_CHECK_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids; no documented error for an invalid target id"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountId;
	const FAccountId InvalidAccountId; // default-constructed: handle 0, IsValid() is false
	FBatchQueryOutcome Outcome, ValidOnlyOutcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Local user has cached stats, so a failure can only come from the invalid target id.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)7) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Control: InvalidUser is also the local-user error, so the logged-in local user must still be accepted.
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId }, { "Stat_Use_Set" }, ValidOnlyOutcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(ValidOnlyOutcome.IsSet());
			REQUIRE_OP(ValidOnlyOutcome.GetValue());
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { InvalidAccountId }, { "Stat_Use_Set" }, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			CAPTURE(Result);
			// A fixed Null may reject the invalid handle as InvalidUser or InvalidParams (as the Presence invalid-id cases accept).
			CHECK(FailedWithOneOf(Result, { Errors::InvalidUser(), Errors::InvalidParams() }));
		});

	RunToCompletion();
}

// Hidden: Null gap, FStatsCommon::BatchQueryStats validates only the local user (StatsCommon.cpp:140) and returns Ok with
// config defaults for an invalid target (StatsCommon.cpp:150-156). Open contract question for the IStats owner; UE-421736.
STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a TargetUserIds array with one valid target user ID and one invalid target user ID", "[.]" NULLBUG_STATS_NO_PARAM_CHECK_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids; no documented error for an invalid target id"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountId;
	const FAccountId InvalidAccountId; // default-constructed: handle 0, IsValid() is false
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100);
	FBatchQueryOutcome Outcome, ValidOnlyOutcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId, InvalidAccountId }, { "Stat_Use_Set" }, Outcome);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// The failed query returns no entries, so check the valid user's value with the valid target alone.
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId }, { "Stat_Use_Set" }, ValidOnlyOutcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			CAPTURE(Result);
			// A fixed Null may reject the invalid handle as InvalidUser or InvalidParams (as the Presence invalid-id cases accept).
			CHECK(FailedWithOneOf(Result, { Errors::InvalidUser(), Errors::InvalidParams() }));

			REQUIRE(ValidOnlyOutcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& ValidOnly = ValidOnlyOutcome.GetValue();
			REQUIRE_OP(ValidOnly);
			const TArray<FUserStats>& UsersStats = ValidOnly.GetOkValue().UsersStats;
			CHECK(UsersStats.Num() == 1);
			const FUserStats* ValidEntry = FindEntryFor(UsersStats, AccountId);
			REQUIRE(ValidEntry != nullptr);
			CHECK(ValidEntry->Stats.Num() == 1);
			REQUIRE(ValidEntry->Stats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(ValidEntry->Stats["Stat_Use_Set"].GetInt64(), ExpectedSet);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify BatchQueryStats returns an empty array if given an empty TargetUserIds array and an empty StatNames array")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: FStatsCommon returns one entry per target id"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountId;
	FBatchQueryOutcome Outcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)7) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, {}, {}, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			REQUIRE_OP(Result);
			CHECK(Result.GetOkValue().UsersStats.IsEmpty());
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify BatchQueryStats returns an empty array if given an empty TargetUserIds array and a populated StatNames array")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids; FStatsCommon returns one entry per target id"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountId;
	FBatchQueryOutcome Outcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// The local user has stats, but is not a target: it must not appear in the result.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)7) }, { "Stat_Use_Sum", FStatValue((int64)3) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, {}, { "Stat_Use_Set", "Stat_Use_Sum" }, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			REQUIRE_OP(Result);
			CHECK(Result.GetOkValue().UsersStats.IsEmpty());
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify BatchQueryStats returns the correct UserStats (with empty Stats arrays) if given a populated TargetUserIds array and an empty StatNames array", "[MultiAccount]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids; FStatsCommon returns one entry per target id"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountIdA, AccountIdB;
	FBatchQueryOutcome Outcome;

	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue((int64)7) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdB, { { AccountIdB, { { "Stat_Use_Set", FStatValue((int64)8) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountIdA, { AccountIdA, AccountIdB }, {}, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			REQUIRE_OP(Result);
			const TArray<FUserStats>& UsersStats = Result.GetOkValue().UsersStats;
			CHECK(UsersStats.Num() == 2);
			for (const FAccountId* TargetAccountId : { &AccountIdA, &AccountIdB })
			{
				CHECK(NumEntriesFor(UsersStats, *TargetAccountId) == 1);
				const FUserStats* Entry = FindEntryFor(UsersStats, *TargetAccountId);
				REQUIRE(Entry != nullptr);
				CHECK(Entry->Stats.IsEmpty());
			}
		});

	RunToCompletion();
}

// Hidden: Null gap, FStatsCommon::BatchQueryStats validates only the local user (StatsCommon.cpp:140) and
// ReadStatsFromCache skips unknown stat names (StatsCommon.cpp:336-339), so it returns Ok. Open contract question for the
// IStats owner; UE-421736.
STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a StatNames array with an invalid stat", "[.]" NULLBUG_STATS_NO_PARAM_CHECK_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids; no documented error for an unknown stat"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountId;
	FBatchQueryOutcome Outcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Cached value for the queried user, so a failure can only come from the unknown stat name.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue((int64)7) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId }, { "Stat_Not_Configured" }, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			CHECK_OP_ERROR(Result, Errors::InvalidParams());
		});

	RunToCompletion();
}

// Hidden: Null gap, FStatsCommon::BatchQueryStats validates only the local user (StatsCommon.cpp:140) and
// ReadStatsFromCache skips unknown stat names (StatsCommon.cpp:336-339), so it returns Ok. Open contract question for the
// IStats owner; UE-421736.
STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a StatNames array with one valid stat and one invalid stat", "[.]" NULLBUG_STATS_NO_PARAM_CHECK_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids; no documented error for an unknown stat"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountId;
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100);
	FBatchQueryOutcome Outcome, ValidOnlyOutcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId }, { "Stat_Use_Set", "Stat_Not_Configured" }, Outcome);
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// The failed query returns no entries, so check the valid stat's value with the valid stat alone.
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId }, { "Stat_Use_Set" }, ValidOnlyOutcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			CHECK_OP_ERROR(Result, Errors::InvalidParams());

			REQUIRE(ValidOnlyOutcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& ValidOnly = ValidOnlyOutcome.GetValue();
			REQUIRE_OP(ValidOnly);
			const TArray<FUserStats>& UsersStats = ValidOnly.GetOkValue().UsersStats;
			CHECK(UsersStats.Num() == 1);
			const FUserStats* Entry = FindEntryFor(UsersStats, AccountId);
			REQUIRE(Entry != nullptr);
			CHECK(Entry->Stats.Num() == 1);
			REQUIRE(Entry->Stats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(Entry->Stats["Stat_Use_Set"].GetInt64(), ExpectedSet);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify BatchQueryStats returns the correct UserStats for the target user when given one valid target user ID")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids and an empty in-memory cache per case"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountId;
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100);
	const int64 ExpectedSum = ExpectedSet + 1;
	const int64 ExpectedLargest = ExpectedSet + 2;
	const int64 ExpectedSmallest = ExpectedSet + 3;
	FBatchQueryOutcome Outcome;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// First write of each stat on an empty cache stores the value as given, whatever the modify method.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, {
				{ "Stat_Use_Set", FStatValue(ExpectedSet) },
				{ "Stat_Use_Sum", FStatValue(ExpectedSum) },
				{ "Stat_Use_Largest", FStatValue(ExpectedLargest) },
				{ "Stat_Use_Smallest", FStatValue(ExpectedSmallest) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountId, { AccountId }, { "Stat_Use_Set", "Stat_Use_Sum", "Stat_Use_Largest", "Stat_Use_Smallest" }, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			REQUIRE_OP(Result);
			const TArray<FUserStats>& UsersStats = Result.GetOkValue().UsersStats;
			CHECK(UsersStats.Num() == 1);
			CHECK(NumEntriesFor(UsersStats, AccountId) == 1);
			const FUserStats* Entry = FindEntryFor(UsersStats, AccountId);
			REQUIRE(Entry != nullptr);
			const TMap<FString, FStatValue>& Stats = Entry->Stats;
			CHECK(Stats.Num() == 4);
			REQUIRE(Stats.Contains("Stat_Use_Set"));
			REQUIRE(Stats.Contains("Stat_Use_Sum"));
			REQUIRE(Stats.Contains("Stat_Use_Largest"));
			REQUIRE(Stats.Contains("Stat_Use_Smallest"));
			CHECK_EQUAL(Stats["Stat_Use_Set"].GetInt64(), ExpectedSet);
			CHECK_EQUAL(Stats["Stat_Use_Sum"].GetInt64(), ExpectedSum);
			CHECK_EQUAL(Stats["Stat_Use_Largest"].GetInt64(), ExpectedLargest);
			CHECK_EQUAL(Stats["Stat_Use_Smallest"].GetInt64(), ExpectedSmallest);
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify BatchQueryStats returns the correct UserStats for the target users when given one valid stat", "[MultiAccount]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: config stat ids and an empty in-memory cache per case"); }
	using namespace NullStatsBatchQueryStatsTodoBodies;

	FAccountId AccountIdA, AccountIdB;
	const int64 ExpectedSetA = (int64)FMath::RandRange(1, 100);
	const int64 ExpectedSetB = ExpectedSetA + 100; // distinct from A, so a swapped or shared entry shows
	FBatchQueryOutcome Outcome;

	GetLoginPipeline({ AccountIdA, AccountIdB })
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			// Each user also has a second stat that is not queried and must not come back.
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdA, { { AccountIdA, { { "Stat_Use_Set", FStatValue(ExpectedSetA) }, { "Stat_Use_Sum", FStatValue((int64)3) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountIdB, { { AccountIdB, { { "Stat_Use_Set", FStatValue(ExpectedSetB) }, { "Stat_Use_Sum", FStatValue((int64)4) } } } });
		})
		.EmplaceAsyncLambda([&](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			RunBatchQuery(MoveTemp(Promise), Services, AccountIdA, { AccountIdA, AccountIdB }, { "Stat_Use_Set" }, Outcome);
		})
		.EmplaceLambda([&](const IOnlineServicesPtr& Services)
		{
			REQUIRE(Outcome.IsSet());
			const TOnlineResult<FBatchQueryStats>& Result = Outcome.GetValue();
			REQUIRE_OP(Result);
			const TArray<FUserStats>& UsersStats = Result.GetOkValue().UsersStats;
			CHECK(UsersStats.Num() == 2);
			CHECK(NumEntriesFor(UsersStats, AccountIdA) == 1);
			CHECK(NumEntriesFor(UsersStats, AccountIdB) == 1);
			const FUserStats* EntryA = FindEntryFor(UsersStats, AccountIdA);
			const FUserStats* EntryB = FindEntryFor(UsersStats, AccountIdB);
			REQUIRE(EntryA != nullptr);
			REQUIRE(EntryB != nullptr);
			CHECK(EntryA->Stats.Num() == 1);
			CHECK(EntryB->Stats.Num() == 1);
			REQUIRE(EntryA->Stats.Contains("Stat_Use_Set"));
			REQUIRE(EntryB->Stats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(EntryA->Stats["Stat_Use_Set"].GetInt64(), ExpectedSetA);
			CHECK_EQUAL(EntryB->Stats["Stat_Use_Set"].GetInt64(), ExpectedSetB);
		});

	RunToCompletion();
}

// ResetStats tests
// Null implements ResetStats (FStatsCommon::ResetStats, StatsCommon.cpp:166-192, non-shipping only): it rejects a local user
// that is not logged in with InvalidUser before touching the cache.
STATS_TEST_CASE("Verify ResetStats returns a fail message if the local user is not logged in")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: unissued Null account id and InvalidUser error code"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	const FAccountId NotLoggedInAccountId = NullStatsQueryStatsResetStatsTodoBodies::MakeUnknownNullAccountId(0x00FFFFF9);

	// No login step: nobody is logged in.
	GetPipeline()
		.EmplaceLambda([&NotLoggedInAccountId](const IOnlineServicesPtr& Services)
		{
			REQUIRE_FALSE(Services->GetAuthInterface()->IsLoggedIn(NotLoggedInAccountId));
		})
		.EmplaceAsyncLambda([&NotLoggedInAccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			Services->GetStatsInterface()->ResetStats({ NotLoggedInAccountId }).OnComplete([Promise = MoveTemp(Promise)](const TOnlineResult<FResetStats>& Result) mutable
			{
				CHECK_OP_ERROR(Result, Errors::InvalidUser());
				Promise->SetValue(true);
			});
		});

	RunToCompletion();
}

STATS_TEST_CASE("Verify ResetStats returns a fail message if the given local user ID does not match the actual local user ID")
{
	// On Null a mismatched local user reduces to 'not logged in' (single IsLoggedIn check; Null has no Logout, UE-421291).
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: unissued Null account id, Null stat config and InvalidUser error code"); }
	using namespace NullStatsQueryStatsResetStatsTodoBodies;

	FAccountId AccountId;
	const FAccountId OtherLocalAccountId = NullStatsQueryStatsResetStatsTodoBodies::MakeUnknownNullAccountId(0x00FFFFF8);
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100); // never the config default (0), so a reset would show
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId, &ExpectedSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) } } } });
		})
		.EmplaceLambda([&OtherLocalAccountId](const IOnlineServicesPtr& Services)
		{
			REQUIRE_FALSE(Services->GetAuthInterface()->IsLoggedIn(OtherLocalAccountId));
		})
		.EmplaceAsyncLambda([&OtherLocalAccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			Services->GetStatsInterface()->ResetStats({ OtherLocalAccountId }).OnComplete([Promise = MoveTemp(Promise)](const TOnlineResult<FResetStats>& Result) mutable
			{
				CHECK_OP_ERROR(Result, Errors::InvalidUser());
				Promise->SetValue(true);
			});
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsExpectOk(MoveTemp(Promise), Services, AccountId, AccountId, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&QueriedStats, &ExpectedSet](const IOnlineServicesPtr& Services)
		{
			// The logged-in user's stats are untouched by the rejected reset.
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), ExpectedSet);
		});

	RunToCompletion();
}

// UpdateConfig tests
STATS_TEST_CASE("Verify UpdateConfig rerun drops stat definitions removed from config")
{
	GetPipeline()
		.EmplaceLambda([](const IOnlineServicesPtr& Services)
		{
			FStatsCommon* StatsCommon = static_cast<FStatsCommon*>(Services->GetStatsInterface().Get());
			REQUIRE(StatsCommon->GetStatDefinition(TEXT("Stat_Use_Sum")) != nullptr);
			REQUIRE(StatsCommon->GetStatDefinition(TEXT("Stat_Use_Largest")) != nullptr);

			// Simulate a hotfix that removes Stat_Use_Sum, then re-run UpdateConfig against the already-populated map
			const TCHAR* Section = TEXT("OnlineServices.Stats");
			const TCHAR* Key = TEXT("StatDefinitions");
			TArray<FString> SavedDefinitions;
			GConfig->GetArray(Section, Key, SavedDefinitions, GEngineIni);
			REQUIRE(SavedDefinitions.Num() > 0);

			TArray<FString> ModifiedDefinitions = SavedDefinitions;
			ModifiedDefinitions.RemoveAll([](const FString& Definition) { return Definition.Contains(TEXT("Stat_Use_Sum")); });
			GConfig->SetArray(Section, Key, ModifiedDefinitions, GEngineIni);

			StatsCommon->UpdateConfig();

			const bool bRemovedStatDropped = StatsCommon->GetStatDefinition(TEXT("Stat_Use_Sum")) == nullptr;
			const bool bKeptStatSurvived = StatsCommon->GetStatDefinition(TEXT("Stat_Use_Largest")) != nullptr;

			// Restore config and runtime state for the other test cases before asserting
			GConfig->SetArray(Section, Key, SavedDefinitions, GEngineIni);
			StatsCommon->UpdateConfig();

			CHECK(bRemovedStatDropped);
			CHECK(bKeptStatSurvived);
			CHECK(StatsCommon->GetStatDefinition(TEXT("Stat_Use_Sum")) != nullptr);
		});

	RunToCompletion();
}