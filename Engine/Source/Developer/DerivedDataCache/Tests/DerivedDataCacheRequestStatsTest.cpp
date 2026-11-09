// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Async/UniqueLock.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataCacheStats.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataCacheTest.h"
#include "DerivedDataRequestOwner.h"
#include "TestCacheStore.h"
#include "TestHarness.h"

#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

namespace UE::DerivedData
{

/** Returns the stats of the store with the name, or null if it has none. */
[[nodiscard]] static const FCacheStoreStats* FindStoreStats(ICacheEx& Cache, const FStringView Name)
{
	const FCacheStats& CacheStats = Cache.GetCacheStoreOwner().GetCacheStats();
	TUniqueLock Lock(CacheStats.Mutex);
	for (const TUniquePtr<FCacheStoreStats>& Stats : CacheStats.StoreStats)
	{
		if (Name.Equals(Stats->Name, ESearchCase::CaseSensitive))
		{
			return Stats.Get();
		}
	}
	return nullptr;
}

/** Returns the stats of the bucket, or null if nothing has published to it. */
[[nodiscard]] static const FCacheBucketStats* FindBucketStats(ICacheEx& Cache, const FCacheBucket Bucket)
{
	const FCacheStats& CacheStats = Cache.GetCacheStoreOwner().GetCacheStats();
	TUniqueLock Lock(CacheStats.Mutex);
	for (const TUniquePtr<FCacheBucketStats>& Stats : CacheStats.BucketStats)
	{
		if (Stats->Bucket == Bucket)
		{
			return Stats.Get();
		}
	}
	return nullptr;
}

[[nodiscard]] static uint64 GetTotalCount(const FCacheStatsCounters& Counters)
{
	return Counters.CountByStatus[EStatus::Ok] + Counters.CountByStatus[EStatus::Error] + Counters.CountByStatus[EStatus::Canceled];
}

[[nodiscard]] static FCacheKey MakeTestKey(const FCacheBucket Bucket, const uint8 Seed)
{
	return {Bucket, FIoHash::HashBuffer(MakeMemoryView<uint8>({Seed, uint8(Seed + 1), uint8(Seed + 2)}))};
}

constexpr ECacheStoreFlags GLocalStoreFlags = ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store;

TEST_CASE("DerivedData::Cache::Stats::GetRollUp", "[DerivedData]")
{
	// Both owners count requests and logical sizes per bucket. Only FCache measures the visits of a
	// request and adds them up, because the hierarchy relies on its stores to report their own stats.
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	CreateTestCacheStore(TEXT("Store0"), StoreOwner, GLocalStoreFlags, ETestCacheStoreFlags::None);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, GLocalStoreFlags, ETestCacheStoreFlags::None);

	const FCacheBucket Bucket("Test");
	const FValueWithId Value(FValueId::FromName("0"), CreateIndexValue(0, 256));
	const FCacheKey HitKey = MakeTestKey(Bucket, 70);
	const FCacheKey MissKey = MakeTestKey(Bucket, 73);
	Store1->AddRecord(HitKey, {Value});

	FRequestOwner Owner(EPriority::Blocking);
	Cache->Get({{{TEXTVIEW("Hit")}, HitKey, ECachePolicy::Default}, {{TEXTVIEW("Miss")}, MissKey, ECachePolicy::Default}},
		Owner, [](FCacheGetResponse&&) {});
	Owner.Wait();

	const FCacheBucketStats* BucketStats = FindBucketStats(*Cache, Bucket);
	REQUIRE(BucketStats);
	CHECK(BucketStats->Gets.CountByStatus[EStatus::Ok] == 1);
	CHECK(BucketStats->Gets.CountByStatus[EStatus::Error] == 1);
	CHECK(BucketStats->Gets.Sizes.LogicalRead == Value.GetRawSize());
	CHECK(GetTotalCount(BucketStats->Puts) == 0);
}

bool CreateMemoryCacheStore(FStringView Name, FStringView Config, ICacheStoreOwner& Owner);

TEST_CASE("DerivedData::Cache::Stats::LegacyEntryPoints", "[DerivedData]")
{
	// A cache store that implements only the legacy entry points, as the memory cache store does, reports the
	// stats of each request with its response, which counts each visit once under either owner.
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	REQUIRE(CreateMemoryCacheStore(TEXTVIEW("Store"), TEXTVIEW("()"), Cache->GetCacheStoreOwner()));

	const FCacheBucket Bucket("Test");
	const FCacheKey HitKey = MakeTestKey(Bucket, 130);
	const FCacheKey MissKey = MakeTestKey(Bucket, 133);
	const FValue Value = CreateTestValue(4);

	{
		FRequestOwner Owner(EPriority::Blocking);
		Cache->PutValue({{{TEXTVIEW("Put")}, HitKey, Value}}, Owner,
			[](FCachePutValueResponse&& Response) { CHECK(Response.Status == EStatus::Ok); });
		Owner.Wait();
	}
	{
		FRequestOwner Owner(EPriority::Blocking);
		Cache->GetValue({{{TEXTVIEW("Hit")}, HitKey}, {{TEXTVIEW("Miss")}, MissKey}}, Owner, [](FCacheGetValueResponse&&) {});
		Owner.Wait();
	}

	const FCacheStoreStats* Stats = FindStoreStats(*Cache, TEXTVIEW("Store"));
	REQUIRE(Stats);
	CHECK(Stats->Kinds[ECacheStatsRequestKind::Put].CountByStatus[EStatus::Ok] == 1);
	CHECK(GetTotalCount(Stats->Kinds[ECacheStatsRequestKind::Put]) == 1);
	CHECK(Stats->Kinds[ECacheStatsRequestKind::Get].CountByStatus[EStatus::Ok] == 1);
	CHECK(Stats->Kinds[ECacheStatsRequestKind::Get].CountByStatus[EStatus::Error] == 1);
	CHECK(GetTotalCount(Stats->Kinds[ECacheStatsRequestKind::Get]) == 2);
	CHECK(Stats->Kinds[ECacheStatsRequestKind::Put].Sizes.PhysicalWrite > 0);
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
