// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestOwner.h"
#include "MemoryCacheStore.h"
#include "Serialization/CompactBinary.h"
#include "TestCacheStore.h"
#include "TestHarness.h"

namespace UE::DerivedData
{

ICacheEx* CreateCacheStoreHierarchy();
ICacheEx* CreateCacheStoreHierarchy(IMemoryCacheStore*& OutMemoryCache);

[[nodiscard]] static FValue CreateHierarchyTestValue(uint32 Value)
{
	return FValue::Compress(FSharedBuffer::MakeView(MakeMemoryView<uint32>({Value})));
}

namespace HierarchyMemoryCacheTest
{

struct FMemoryCacheFixture
{
	ICacheStoreOwner* Owner = nullptr;
	IMemoryCacheStore* MemoryCache = nullptr;
	TUniquePtr<ICache> RootCache;

	FMemoryCacheFixture()
	{
		ICacheEx* Cache = CreateCacheStoreHierarchy(MemoryCache);
		Owner = &Cache->GetCacheStoreOwner();
		RootCache.Reset(Cache);
	}
};

static bool MemoryCacheHasValue(IMemoryCacheStore& MemoryCache, const FCacheKey& Key)
{
	bool bFound = false;
	FRequestOwner Owner(EPriority::Blocking);
	MemoryCache.GetValue({{{TEXTVIEW("VerifyMemoryCache")}, Key, ECachePolicy::Default}}, Owner,
		[&bFound](FCacheGetValueResponse&& Response, FCacheStoreRequestStats&& Stats)
		{
			bFound = (Response.Status == EStatus::Ok && Response.Value.HasData());
		});
	Owner.Wait();
	return bFound;
}

static bool MemoryCacheHasRecord(IMemoryCacheStore& MemoryCache, const FCacheKey& Key)
{
	bool bFound = false;
	FRequestOwner Owner(EPriority::Blocking);
	MemoryCache.Get({{{TEXTVIEW("VerifyMemoryCache")}, Key, FCacheRecordPolicy(ECachePolicy::Default)}}, Owner,
		[&bFound](FCacheGetResponse&& Response, FCacheStoreRequestStats&& Stats)
		{
			bFound = (Response.Status == EStatus::Ok && !Response.Record.GetValues().IsEmpty()
				&& Algo::AllOf(Response.Record.GetValues(), &FValue::HasData));
		});
	Owner.Wait();
	return bFound;
}

} // HierarchyMemoryCacheTest

TEST_CASE("DerivedData::Cache::Hierarchy::PutHitsMemoryCache", "[DerivedData]")
{
	using namespace HierarchyMemoryCacheTest;

	FMemoryCacheFixture Fixture;

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *Fixture.Owner,
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store,
		ETestCacheStoreFlags::Async);

	const FSharedString Name(TEXTVIEW("Memory-Put"));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({4, 5, 6}))};
	const FValueWithId Value0(FValueId::FromName("0"), CreateHierarchyTestValue(0xabcd));

	const FCacheRecord Record = [&Key, &Value0]
	{
		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);
		return RecordBuilder.Build();
	}();

	FRequestOwner PutOwner(EPriority::Blocking);
	Fixture.RootCache->Put({{Name, Record}}, PutOwner, [](FCachePutResponse&&) {});

	CHECK(MemoryCacheHasRecord(*Fixture.MemoryCache, Key));
	CHECK(Store0->FindRecord(Key).IsEmpty());

	Store0->ExecuteAsync();
	PutOwner.Wait();

	CHECK_FALSE(MemoryCacheHasRecord(*Fixture.MemoryCache, Key));
	CHECK(Algo::AllOf(Store0->FindRecord(Key), &FValue::HasData));
}

TEST_CASE("DerivedData::Cache::Hierarchy::PutValueHitsMemoryCache", "[DerivedData]")
{
	using namespace HierarchyMemoryCacheTest;

	FMemoryCacheFixture Fixture;

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *Fixture.Owner,
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store,
		ETestCacheStoreFlags::Async);

	const FSharedString Name(TEXTVIEW("Memory-PutValue"));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({1, 2, 3}))};
	const FValue Value = CreateHierarchyTestValue(0x1234);

	// The write to the memory cache synchronous. PutValue must populate the memory cache before returning,
	// even though the test store has only queued its async work.
	FRequestOwner PutOwner(EPriority::Blocking);
	Fixture.RootCache->PutValue({{Name, Key, Value}}, PutOwner, [](FCachePutValueResponse&&) {});

	CHECK(MemoryCacheHasValue(*Fixture.MemoryCache, Key));
	CHECK_FALSE(Store0->FindValue(Key).HasData());

	// Process requests on the test store. The entry in the memory cache must be cleared once the queued put completes.
	Store0->ExecuteAsync();
	PutOwner.Wait();

	CHECK_FALSE(MemoryCacheHasValue(*Fixture.MemoryCache, Key));
	CHECK(Store0->FindValue(Key).HasData());
}

TEST_CASE("DerivedData::Cache::Hierarchy::MemoryCacheServesGetThroughHierarchy", "[DerivedData]")
{
	using namespace HierarchyMemoryCacheTest;

	FMemoryCacheFixture Fixture;

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *Fixture.Owner,
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store,
		ETestCacheStoreFlags::Async);

	const FSharedString Name(TEXTVIEW("Memory-IntegratedGet"));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({7, 8, 9}))};
	const FValue Value = CreateHierarchyTestValue(0x5a5a);

	FRequestOwner PutOwner(EPriority::Blocking);
	Fixture.RootCache->PutValue({{Name, Key, Value, ECachePolicy::Default}}, PutOwner, [](FCachePutValueResponse&&) {});

	// A Get going through the full hierarchy should be served by the memory cache without
	// waiting for the test store to complete its queued put.
	{
		FRequestOwner GetOwner(EPriority::Blocking);
		bool bGotValue = false;
		FValue GotValue;
		Fixture.RootCache->GetValue({{Name, Key, ECachePolicy::Default}}, GetOwner,
			[&bGotValue, &GotValue](FCacheGetValueResponse&& Response)
			{
				bGotValue = (Response.Status == EStatus::Ok && Response.Value.HasData());
				GotValue = Response.Value;
			});
		GetOwner.Wait();
		CHECK(bGotValue);
		CHECK(GotValue.GetRawHash() == Value.GetRawHash());
		CHECK(!Store0->GetStartedRequests().ContainsByPredicate([](const FTestCacheStoreRequest& Request)
		{
			return Request.Op == ECacheStoreOp::Query;
		}));
	}

	Store0->ExecuteAsync();
	PutOwner.Wait();

	// After the test put completes, the hierarchy still returns the value, now from Store0.
	{
		FRequestOwner GetOwner(EPriority::Blocking);
		bool bGotValue = false;
		Fixture.RootCache->GetValue({{Name, Key, ECachePolicy::Default}}, GetOwner,
			[&bGotValue](FCacheGetValueResponse&& Response)
			{
				bGotValue = (Response.Status == EStatus::Ok && Response.Value.HasData());
			});
		Store0->ExecuteAsync();
		GetOwner.Wait();
		CHECK(bGotValue);
		CHECK(Algo::CountIf(Store0->GetStartedRequests(), [](const FTestCacheStoreRequest& Request)
		{
			return Request.Op == ECacheStoreOp::Query;
		}) == 1);
	}
}

TEST_CASE("DerivedData::Cache::Hierarchy::MemoryCacheCleansUpOnCancel", "[DerivedData]")
{
	using namespace HierarchyMemoryCacheTest;

	FMemoryCacheFixture Fixture;

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *Fixture.Owner,
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store,
		ETestCacheStoreFlags::Async);

	const FSharedString Name(TEXTVIEW("Memory-Cancel"));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({10, 11, 12}))};
	const FValue Value = CreateHierarchyTestValue(0xDEAD);

	FRequestOwner PutOwner(EPriority::Normal);
	Fixture.RootCache->PutValue({{Name, Key, Value, ECachePolicy::Default}}, PutOwner, [](FCachePutValueResponse&&) {});

	// Cancel before the test store has processed the request. The memory cache entry must be cleaned up
	// to ensure the next put for this key starts from a clean slate.
	PutOwner.Cancel();

	Store0->ExecuteAsync();
	PutOwner.Wait();

	CHECK_FALSE(MemoryCacheHasValue(*Fixture.MemoryCache, Key));
	CHECK(Store0->GetCanceledRequestCount() == 1);
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
