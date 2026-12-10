// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/Stats/UpdateStatsHelper.h"
#include "Online/Stats.h"
#include "Online/StatsCommon.h"

#define STATS_TAGS "[Stats]"
#define STATS_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, STATS_TAGS __VA_ARGS__)

// Cases register for every DefaultServices entry. Every case asserts Null (FStatsCommon) semantics and SKIPs on any other service.

namespace StatsCacheEventTestsPrivate
{
	void QueryStatsInto(FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services, const FAccountId& AccountId, const TArray<FString>& StatNames, TMap<FString, FStatValue>& OutStats)
	{
		Services->GetStatsInterface()->QueryStats({ AccountId, AccountId, StatNames }).OnComplete([Promise = MoveTemp(Promise), &OutStats](const TOnlineResult<FQueryStats>& Result) mutable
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
	bool GetCachedStatsFor(const IOnlineServicesPtr& Services, const FAccountId& AccountId, TMap<FString, FStatValue>& OutStats)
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
}

// GetCachedStats tests
STATS_TEST_CASE("Verify GetCachedStats has no entry for a user before any stats call, and returns the values QueryStats returned after an update")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: empty in-memory stats cache per test; other services may share a cached account across cases"); }
	using namespace StatsCacheEventTestsPrivate;

	FAccountId AccountId;
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&AccountId](const IOnlineServicesPtr& Services)
		{
			TMap<FString, FStatValue> CachedStats;
			CHECK_FALSE(GetCachedStatsFor(Services, AccountId, CachedStats));
		})
		.EmplaceAsyncLambda([&AccountId, &ExpectedSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(ExpectedSet) }, { "Stat_Use_Sum", FStatValue((int64)3) } } } });
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsInto(MoveTemp(Promise), Services, AccountId, { "Stat_Use_Set", "Stat_Use_Sum" }, QueriedStats);
		})
		.EmplaceLambda([&AccountId, &QueriedStats, &ExpectedSet](const IOnlineServicesPtr& Services)
		{
			TMap<FString, FStatValue> CachedStats;
			REQUIRE(GetCachedStatsFor(Services, AccountId, CachedStats));
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			REQUIRE(QueriedStats.Contains("Stat_Use_Sum"));
			REQUIRE(CachedStats.Contains("Stat_Use_Set"));
			REQUIRE(CachedStats.Contains("Stat_Use_Sum"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), ExpectedSet);
			CHECK(CachedStats["Stat_Use_Set"] == QueriedStats["Stat_Use_Set"]);
			CHECK(CachedStats["Stat_Use_Sum"] == QueriedStats["Stat_Use_Sum"]);
		});

	RunToCompletion();
}

// Hidden until FStatsCommon::QueryStats fills the cache (IStats::GetCachedStats doc; StatsCommon.cpp:99-107 only reads it).
// Not a one-line fix. Tracked: UE-421206.
STATS_TEST_CASE("Verify GetCachedStats returns the queried stats for a user after QueryStats alone", "[.]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: empty in-memory stats cache before the first query"); }
	using namespace StatsCacheEventTestsPrivate;

	FAccountId AccountId;
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&AccountId](const IOnlineServicesPtr& Services)
		{
			TMap<FString, FStatValue> CachedStats;
			CHECK_FALSE(GetCachedStatsFor(Services, AccountId, CachedStats));
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsInto(MoveTemp(Promise), Services, AccountId, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&AccountId, &QueriedStats](const IOnlineServicesPtr& Services)
		{
			TMap<FString, FStatValue> CachedStats;
			REQUIRE(GetCachedStatsFor(Services, AccountId, CachedStats));
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			REQUIRE(CachedStats.Contains("Stat_Use_Set"));
			CHECK(CachedStats["Stat_Use_Set"] == QueriedStats["Stat_Use_Set"]);
		});

	RunToCompletion();
}

// OnStatsUpdated tests
STATS_TEST_CASE("Verify OnStatsUpdated fires once per UpdateStats with the updated user and stats")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: other services' OnStatsUpdated broadcast is unverified"); }
	FAccountId AccountId;
	FOnlineEventDelegateHandle Handle;
	TArray<FStatsUpdated> ReceivedEvents;
	const int64 FirstSet = (int64)FMath::RandRange(1, 100);
	const int64 SecondSet = FirstSet + 1;

	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&Handle, &ReceivedEvents](const IOnlineServicesPtr& Services)
		{
			Handle = Services->GetStatsInterface()->OnStatsUpdated().Add([&ReceivedEvents](const FStatsUpdated& Event)
			{
				ReceivedEvents.Add(Event);
			});
		})
		.EmplaceAsyncLambda([&AccountId, &FirstSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(FirstSet) }, { "Stat_Use_Sum", FStatValue((int64)2) } } } });
		})
		.EmplaceLambda([&AccountId, &ReceivedEvents, &FirstSet](const IOnlineServicesPtr& Services)
		{
			REQUIRE(ReceivedEvents.Num() == 1);
			const FStatsUpdated& Event = ReceivedEvents[0];
			CHECK(Event.LocalAccountId == AccountId);
			REQUIRE(Event.UpdateUsersStats.Num() == 1);
			CHECK(Event.UpdateUsersStats[0].AccountId == AccountId);
			const TMap<FString, FStatValue>& Stats = Event.UpdateUsersStats[0].Stats;
			CHECK(Stats.Num() == 2);
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(Stats.Contains("Stat_Use_Set"));
			REQUIRE(Stats.Contains("Stat_Use_Sum"));
			CHECK_EQUAL(Stats["Stat_Use_Set"].GetInt64(), FirstSet);
			CHECK_EQUAL(Stats["Stat_Use_Sum"].GetInt64(), (int64)2);
		})
		.EmplaceAsyncLambda([&AccountId, &SecondSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			UpdateStats_Fixture(MoveTemp(Promise), Services, AccountId, { { AccountId, { { "Stat_Use_Set", FStatValue(SecondSet) } } } });
		})
		.EmplaceLambda([&AccountId, &Handle, &ReceivedEvents, &SecondSet](const IOnlineServicesPtr& Services)
		{
			Handle.Unbind();
			REQUIRE(ReceivedEvents.Num() == 2);
			const FStatsUpdated& Event = ReceivedEvents[1];
			REQUIRE(Event.UpdateUsersStats.Num() == 1);
			CHECK(Event.UpdateUsersStats[0].AccountId == AccountId);
			const TMap<FString, FStatValue>& Stats = Event.UpdateUsersStats[0].Stats;
			CHECK(Stats.Num() == 1);
			REQUIRE(Stats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(Stats["Stat_Use_Set"].GetInt64(), SecondSet);
		});

	RunToCompletion();
}

// TriggerEvent tests
// FStatsCommon::TriggerEvent (StatsCommon.cpp:113-132) ignores EventName and maps each event parameter onto the stat of the
// same name, then runs UpdateStats. The Null config has no event definitions; coupled with the hidden case below.
STATS_TEST_CASE("Verify TriggerEvent with a parameter naming a configured stat updates that stat")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: FStatsCommon maps event params to stats in memory"); }
	using namespace StatsCacheEventTestsPrivate;

	FAccountId AccountId;
	const int64 ExpectedSet = (int64)FMath::RandRange(1, 100);
	TMap<FString, FStatValue> QueriedStats;

	GetLoginPipeline({ AccountId })
		.EmplaceAsyncLambda([&AccountId, &ExpectedSet](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			FTriggerEvent::Params Params;
			Params.LocalAccountId = AccountId;
			Params.EventName = TEXT("Stat_Use_Set"); // EventName is ignored by FStatsCommon; set for readability
			Params.EventParams.Emplace(TEXT("Stat_Use_Set"), FSchemaVariant(ExpectedSet));
			Services->GetStatsInterface()->TriggerEvent(MoveTemp(Params)).OnComplete([Promise = MoveTemp(Promise)](const TOnlineResult<FTriggerEvent>& Result) mutable
			{
				CHECK_OP(Result);
				Promise->SetValue(Result.IsOk());
			});
		})
		.EmplaceAsyncLambda([&AccountId, &QueriedStats](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			QueryStatsInto(MoveTemp(Promise), Services, AccountId, { "Stat_Use_Set" }, QueriedStats);
		})
		.EmplaceLambda([&QueriedStats, &ExpectedSet](const IOnlineServicesPtr& Services)
		{
			// TMap operator[] on a missing key is a fatal assert: fail the test instead.
			REQUIRE(QueriedStats.Contains("Stat_Use_Set"));
			CHECK_EQUAL(QueriedStats["Stat_Use_Set"].GetInt64(), ExpectedSet);
		});

	RunToCompletion();
}

// Hidden: Null skips params with no stat definition (StatsCommon.cpp:256), so this completes Ok, adds an empty cache entry for
// the user and broadcasts OnStatsUpdated with the unknown stat, instead of failing. Tests only the unknown parameter (EventName is
// ignored, see the case above). Open contract question for the IStats owner: is the code InvalidParams? IStats::TriggerEvent does
// not document it. Not a one-line fix. Tracked: UE-421206.
STATS_TEST_CASE("Verify TriggerEvent fails with InvalidParams for an event parameter naming no configured stat", "[.]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null) { SKIP("Null semantics: Null stat config and error code"); }
	FAccountId AccountId;
	FOnlineEventDelegateHandle Handle;
	int32 NumEvents = 0;

	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&Handle, &NumEvents](const IOnlineServicesPtr& Services)
		{
			Handle = Services->GetStatsInterface()->OnStatsUpdated().Add([&NumEvents](const FStatsUpdated&) { ++NumEvents; });
		})
		.EmplaceAsyncLambda([&AccountId](FAsyncLambdaResult Promise, const IOnlineServicesPtr& Services)
		{
			FTriggerEvent::Params Params;
			Params.LocalAccountId = AccountId;
			Params.EventName = TEXT("Event_Not_Configured");
			Params.EventParams.Emplace(TEXT("Stat_Not_Configured"), FSchemaVariant((int64)1));
			Services->GetStatsInterface()->TriggerEvent(MoveTemp(Params)).OnComplete([Promise = MoveTemp(Promise)](const TOnlineResult<FTriggerEvent>& Result) mutable
			{
				CHECK_OP_ERROR(Result, Errors::InvalidParams());
				Promise->SetValue(true);
			});
		})
		.EmplaceLambda([&Handle, &NumEvents](const IOnlineServicesPtr& Services)
		{
			Handle.Unbind();
			CHECK(NumEvents == 0);
		});

	RunToCompletion();
}
