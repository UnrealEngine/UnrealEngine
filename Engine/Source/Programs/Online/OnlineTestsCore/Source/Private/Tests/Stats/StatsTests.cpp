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
STATS_TEST_CASE("Verify UpdateStats returns a fail message if the local user is not logged in, and makes no changes to any users' stats")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats returns a fail message of the given local user ID does not match the actual local user ID, and makes no changes to any users' stats")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats makes no changes to any users' stats if given an empty UserStats array")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats makes no changes to a user's stats if given a UserStats array that contains their user ID but the respective inner stats array is empty")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats returns a fail message if given a UserStats array that contains an invalid user ID")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats returns a fail message if given a UserStats array that contains one valid user ID and one invalid user ID, and does not update the valid user's stats")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats updates a user's stats if given two stats to update")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats updates a user's stats if given a stat with the same value they already have, but the value does not change")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats returns a fail message if given an invalid stat")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateState returns a fail message if given one valid stat and one invalid stat for a user, and makes no changes")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats returns a fail message if given a valid stat for one user and an invalid stat for another user, and makes no changes to either user's stats")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats updates the correct stats if given one stat for one user and a different stat for another user")
{
	// TODO
}

STATS_TEST_CASE("Verify UpdateStats updates the stats to correct values if given one value for one user and a different value for the same stat of another user")
{
	// TODO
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
STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if the local user is not logged in")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if the given local user ID does not match the actual local user ID")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a TargetUserIds array with one invalid target user ID")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a TargetUserIds array with one valid target user ID and one invalid target user ID")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns an empty array if given an empty TargetUserIds array and an empty StatNames array")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns an empty array if given an empty TargetUserIds array and a populated StatNames array")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns the correct UserStats (with empty Stats arrays) if given a populated TargetUserIds array and an empty StatNames array")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a StatNames array with an invalid stat")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns a fail message if given a StatNames array with one valid stat and one invalid stat")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns the correct UserStats for the target user when given one valid target user ID")
{
	// TODO
}

STATS_TEST_CASE("Verify BatchQueryStats returns the correct UserStats for the target users when given one valid stat")
{
	// TODO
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