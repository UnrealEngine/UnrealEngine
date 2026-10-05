// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "DerivedDataCache.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataCacheTest.h"
#include "DerivedDataRequestOwner.h"
#include "TestCacheStore.h"
#include "TestHarness.h"

#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

namespace UE::DerivedData
{

TEST_CASE("DerivedData::Cache::BlockingRequestOwner", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async | ETestCacheStoreFlags::Wait);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2, 3}))};

	SECTION("Owner has correct request barriers in place when requests are created within a blocking operation")
	{
		FRequestOwner Owner(EPriority::Blocking);
		Cache->GetValue({{{TEXTVIEW("Get")}, Key, ECachePolicy::Default, 12345}}, Owner, [](FCacheGetValueResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Error);
		});

		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 1);
		Store1->ExecuteAsync();

		Owner.Wait();
	}
}

TEST_CASE("DerivedData::Cache::ReleaseOnComplete", "[DerivedData]")
{
	// The completion callback is destroyed once it has been invoked for the last request in the batch, which
	// releases what it captured even while the batch continues to store to later stores. Store1 is async and
	// is left unexecuted to keep the batch alive past the response from Store0.
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateTestValue(0));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({5, 7, 9}))};
	const FSharedString Name(TEXTVIEW("ReleaseOnComplete"));

	TSharedPtr<int32> Capture = MakeShared<int32>();
	const TWeakPtr<int32> WeakCapture = Capture;
	int32 CallCount = 0;
	FRequestOwner Owner(EPriority::Normal);

	SECTION("A record put releases the callback while it stores to a later store")
	{
		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);
		Cache->Put({{Name, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner,
			[Capture = MoveTemp(Capture), &CallCount](FCachePutResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				++CallCount;
			});
		Owner.Wait();

		CHECK(CallCount == 1);
		CHECK(Store1->FindRecord(Key).IsEmpty());
		CHECK_FALSE(WeakCapture.IsValid());

		Store1->ExecuteAsync();
		CHECK_FALSE(Store1->FindRecord(Key).IsEmpty());
	}

	SECTION("A value put releases the callback while it stores to a later store")
	{
		Cache->PutValue({{Name, Key, Value0, ECachePolicy::Default, 12345}}, Owner,
			[Capture = MoveTemp(Capture), &CallCount](FCachePutValueResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				++CallCount;
			});
		Owner.Wait();

		CHECK(CallCount == 1);
		CHECK_FALSE(Store1->FindValue(Key).HasData());
		CHECK_FALSE(WeakCapture.IsValid());

		Store1->ExecuteAsync();
		CHECK(Store1->FindValue(Key).HasData());
	}

	SECTION("A record get hit releases the callback while it stores to a later store")
	{
		Store0->AddRecord(Key, {Value0});

		Cache->Get({{Name, Key, ECachePolicy::Default, 12345}}, Owner,
			[Capture = MoveTemp(Capture), &CallCount](FCacheGetResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				++CallCount;
			});
		Owner.Wait();

		CHECK(CallCount == 1);
		CHECK(Store1->FindRecord(Key).IsEmpty());
		CHECK_FALSE(WeakCapture.IsValid());

		Store1->ExecuteAsync();
		CHECK_FALSE(Store1->FindRecord(Key).IsEmpty());
	}

	SECTION("A value get hit releases the callback while it stores to a later store")
	{
		Store0->AddValue(Key, Value0);

		Cache->GetValue({{Name, Key, ECachePolicy::Default, 12345}}, Owner,
			[Capture = MoveTemp(Capture), &CallCount](FCacheGetValueResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				++CallCount;
			});
		Owner.Wait();

		CHECK(CallCount == 1);
		CHECK_FALSE(Store1->FindValue(Key).HasData());
		CHECK_FALSE(WeakCapture.IsValid());

		Store1->ExecuteAsync();
		CHECK(Store1->FindValue(Key).HasData());
	}

	SECTION("A chunk get hit releases the callback")
	{
		// The hierarchy never replicates the content that chunk requests read, so only FCache keeps the
		// batch alive past the response.
		Store0->AddValue(Key, Value0);

		Cache->GetChunks({{Name, Key, {}, 0, MAX_uint64, {}, ECachePolicy::Default, 12345}}, Owner,
			[Capture = MoveTemp(Capture), &CallCount](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				++CallCount;
			});
		Owner.Wait();

		CHECK(CallCount == 1);
		CHECK_FALSE(Store1->FindValue(Key).HasData());
		CHECK_FALSE(WeakCapture.IsValid());

		Store1->ExecuteAsync();
	}
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
