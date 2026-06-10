// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Algo/AllOf.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestOwner.h"
#include "MemoryCacheStore.h"
#include "TestCacheStore.h"
#include "TestHarness.h"
#include "Tests/WarnFilterScope.h"

namespace UE::DerivedData
{

ICacheEx* CreateCacheStoreHierarchy(ICacheStoreOwner*& OutOwner);
ICacheEx* CreateCacheStoreHierarchy(ICacheStoreOwner*& OutOwner, IMemoryCacheStore*& OutMemoryCache);

static FValue CreateHierarchyTestValue(uint32 Value)
{
	return FValue::Compress(FSharedBuffer::MakeView(MakeMemoryView<uint32>({Value})));
}

TEST_CASE("DerivedData::Cache::Hierarchy::PartialRecordPropagation", "[DerivedData]")
{
	ICacheStoreOwner* StoreOwner = nullptr;
	TUniquePtr<ICache> Hierarchy(CreateCacheStoreHierarchy(StoreOwner));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueId Id1 = FValueId::FromName("1");
	const FValueId Id2 = FValueId::FromName("2");
	const FValueWithId Value0(Id0, CreateHierarchyTestValue(0));
	const FValueWithId Value1(Id1, CreateHierarchyTestValue(1));
	const FValueWithId Value2(Id2, CreateHierarchyTestValue(2));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2}))};

	Store0->AddRecord(Key, {Value0, Value1.RemoveData(), Value2.RemoveData()});
	Store1->AddRecord(Key, {Value0, Value1, Value2.RemoveData()});
	Store2->AddRecord(Key, {Value0, Value1, Value2});

	FCacheRecordPolicyBuilder PolicyBuilder(ECachePolicy::Default);
	PolicyBuilder.AddValuePolicy(Id0, ECachePolicy::Local);

	FRequestOwner Owner(EPriority::Normal);
	Hierarchy->Get({{{TEXTVIEW("PropagatePartial")}, Key, PolicyBuilder.Build(), 12345}}, Owner, [](FCacheGetResponse&& Response)
	{
		CHECK(Response.UserData == 12345);
		CHECK(Response.Status == EStatus::Ok);
		CHECK(Response.Record.GetValues().Num() == 3);
		CHECK(Algo::AllOf(Response.Record.GetValues(), &FValue::HasData));
	});

	// Check that every value is requested from Store0.
	CHECK(Store0->GetTotalRequestCount() == 1);
	CHECK(Store1->GetTotalRequestCount() == 0);
	CHECK(Store2->GetTotalRequestCount() == 0);
	REQUIRE(Store0->GetGetRequests().Num() == 1);
	const FCacheGetRequest& Request0 = Store0->GetGetRequests()[0];
	CHECK(Request0.Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
	CHECK(Request0.Policy.GetValuePolicy(Id0) == ECachePolicy::Local);
	CHECK(Request0.Policy.GetValuePolicies().Num() == 1);

	Store0->ExecuteAsync();

	// Check that every value except Value0 is requested from Store1.
	CHECK(Store0->GetTotalRequestCount() == 1);
	CHECK(Store1->GetTotalRequestCount() == 1);
	CHECK(Store2->GetTotalRequestCount() == 0);
	REQUIRE(Store1->GetGetRequests().Num() == 1);
	const FCacheGetRequest& Request1 = Store1->GetGetRequests()[0];
	CHECK(Request1.Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
	CHECK(Request1.Policy.GetValuePolicy(Id0) == ECachePolicy::None);
	CHECK(Request1.Policy.GetValuePolicies().Num() == 1);

	Store1->ExecuteAsync();

	// Check that every value except Value0 and Value1 is requested from Store2.
	CHECK(Store0->GetTotalRequestCount() == 1);
	CHECK(Store1->GetTotalRequestCount() == 1);
	CHECK(Store2->GetTotalRequestCount() == 1);
	REQUIRE(Store2->GetGetRequests().Num() == 1);
	const FCacheGetRequest& Request2 = Store2->GetGetRequests()[0];
	CHECK(Request2.Policy.GetRecordPolicy() == ECachePolicy::Default);
	CHECK(Request2.Policy.GetValuePolicy(Id0) == ECachePolicy::None);
	CHECK(Request2.Policy.GetValuePolicy(Id1) == ECachePolicy::None);
	CHECK(Request2.Policy.GetValuePolicies().Num() == 2);

	Store2->ExecuteAsync();

	// Check that the complete record is put to Store0.
	CHECK(Store0->GetTotalRequestCount() == 2);
	REQUIRE(Store0->GetPutRequests().Num() == 1);
	const FCachePutRequest& PutRequest0 = Store0->GetPutRequests()[0];
	CHECK(PutRequest0.Policy.GetRecordPolicy() == ECachePolicy::Store);
	CHECK(PutRequest0.Policy.GetValuePolicy(Id0) == ECachePolicy::StoreLocal);
	CHECK(PutRequest0.Policy.GetValuePolicies().Num() == 1);
	CHECK(PutRequest0.Record.GetValues().Num() == 3);
	CHECK(Algo::AllOf(PutRequest0.Record.GetValues(), &FValue::HasData));

	CHECK(!Store0->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));
	CHECK(!Store0->FindContent(Value2.GetRawHash(), Value2.GetRawSize()));
	Store0->ExecuteAsync();
	CHECK(Store0->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));
	CHECK(Store0->FindContent(Value2.GetRawHash(), Value2.GetRawSize()));

	// Check that the complete record is put to Store1.
	CHECK(Store1->GetTotalRequestCount() == 2);
	REQUIRE(Store1->GetPutRequests().Num() == 1);
	const FCachePutRequest& PutRequest1 = Store1->GetPutRequests()[0];
	CHECK(PutRequest1.Policy.GetRecordPolicy() == ECachePolicy::Store);
	CHECK(PutRequest1.Policy.GetValuePolicy(Id0) == ECachePolicy::StoreLocal);
	CHECK(PutRequest1.Policy.GetValuePolicies().Num() == 1);
	CHECK(PutRequest1.Record.GetValues().Num() == 3);
	CHECK(Algo::AllOf(PutRequest1.Record.GetValues(), &FValue::HasData));

	CHECK(!Store1->FindContent(Value2.GetRawHash(), Value2.GetRawSize()));
	Store1->ExecuteAsync();
	CHECK(Store1->FindContent(Value2.GetRawHash(), Value2.GetRawSize()));

	// Wait to ensure that the counts checked below are final.
	Owner.Wait();

	// Check that the stores are not accessed again.
	CHECK(Store0->GetTotalRequestCount() == 2);
	CHECK(Store1->GetTotalRequestCount() == 2);
	CHECK(Store2->GetTotalRequestCount() == 1);
}

TEST_CASE("DerivedData::Cache::Hierarchy::PartialNonDeterministicRecordPropagation", "[DerivedData]")
{
	ICacheStoreOwner* StoreOwner = nullptr;
	TUniquePtr<ICache> Hierarchy(CreateCacheStoreHierarchy(StoreOwner));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueId Id1 = FValueId::FromName("1");
	const FValueId Id2 = FValueId::FromName("2");
	const FValueWithId Value0(Id0, CreateHierarchyTestValue(0));
	const FValueWithId Value1(Id1, CreateHierarchyTestValue(1));
	const FValueWithId Value2(Id2, CreateHierarchyTestValue(2));
	const FValueWithId Value0Diff(Id0, CreateHierarchyTestValue(3));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2, 3}))};

	SECTION("Store is requeried if its response contains differing values that were not queried initially")
	{
		Store0->AddRecord(Key, {Value0, Value1.RemoveData(), Value2});
		Store1->AddRecord(Key, {Value0Diff, Value1, Value2.RemoveData()});
		Store2->AddRecord(Key, {Value0Diff, Value1, Value2});

		FCacheRecordPolicyBuilder PolicyBuilder(ECachePolicy::Default);
		PolicyBuilder.AddValuePolicy(Id0, ECachePolicy::Local);

		FRequestOwner Owner(EPriority::Normal);
		Hierarchy->Get({{{TEXTVIEW("PropagatePartial")}, Key, PolicyBuilder.Build(), 12345}}, Owner, [&Id0, &Value0Diff](FCacheGetResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
			CHECK(Response.Record.GetValues().Num() == 3);
			CHECK(Algo::AllOf(Response.Record.GetValues(), &FValue::HasData));
			CHECK(Response.Record.GetValue(Id0) == Value0Diff);
		});

		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 0);
		CHECK(Store2->GetTotalRequestCount() == 0);
		Store0->ExecuteAsync();

		// Check that only Value1 is requested from Store1.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 1);
		CHECK(Store2->GetTotalRequestCount() == 0);
		REQUIRE(Store1->GetGetRequests().Num() == 1);
		const FCacheGetRequest& Request1 = Store1->GetGetRequests()[0];
		CHECK(Request1.Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Request1.Policy.GetValuePolicy(Id0) == ECachePolicy::None);
		CHECK(Request1.Policy.GetValuePolicy(Id2) == ECachePolicy::None);
		CHECK(Request1.Policy.GetValuePolicies().Num() == 2);
		Store1->ExecuteAsync();

		// Check that only Value0 is requested from Store1.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 2);
		CHECK(Store2->GetTotalRequestCount() == 0);
		REQUIRE(Store1->GetGetRequests().Num() == 2);
		const FCacheGetRequest& Request1Repeat = Store1->GetGetRequests()[1];
		CHECK(Request1Repeat.Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Request1Repeat.Policy.GetValuePolicy(Id0) == ECachePolicy::Local);
		CHECK(Request1Repeat.Policy.GetValuePolicy(Id1) == ECachePolicy::None);
		CHECK(Request1Repeat.Policy.GetValuePolicy(Id2) == ECachePolicy::None);
		CHECK(Request1Repeat.Policy.GetValuePolicies().Num() == 3);
		Store1->ExecuteAsync();

		// Execute stores to Store0 and Store2.
		Store0->ExecuteAsync();
		Store2->ExecuteAsync();

		// Wait to ensure that the counts checked below are final.
		Owner.Wait();

		// Check that the complete record was put to Store0 and Store2.
		REQUIRE(Store0->GetPutRequests().Num() == 1);
		REQUIRE(Store2->GetPutRequests().Num() == 1);
		CHECK(Algo::AllOf(Store0->GetPutRequests()[0].Record.GetValues(), &FValue::HasData));
		CHECK(Algo::AllOf(Store2->GetPutRequests()[0].Record.GetValues(), &FValue::HasData));

		// Check that the stores are not accessed again.
		CHECK(Store0->GetTotalRequestCount() == 2);
		CHECK(Store1->GetTotalRequestCount() == 2);
		CHECK(Store2->GetTotalRequestCount() == 1);
	}

	SECTION("Store is not requeried if its response contains differing values that were queried initially")
	{
		Store0->AddRecord(Key, {Value0.RemoveData(), Value1.RemoveData(), Value2});
		Store1->AddRecord(Key, {Value0Diff, Value1, Value2.RemoveData()});
		Store2->AddRecord(Key, {Value0Diff, Value1, Value2});

		FCacheRecordPolicyBuilder PolicyBuilder(ECachePolicy::Default);
		PolicyBuilder.AddValuePolicy(Id0, ECachePolicy::Local);

		FRequestOwner Owner(EPriority::Normal);
		Hierarchy->Get({{{TEXTVIEW("PropagatePartial")}, Key, PolicyBuilder.Build(), 12345}}, Owner, [&Id0, &Value0Diff](FCacheGetResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
			CHECK(Response.Record.GetValues().Num() == 3);
			CHECK(Algo::AllOf(Response.Record.GetValues(), &FValue::HasData));
			CHECK(Response.Record.GetValue(Id0) == Value0Diff);
		});

		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 0);
		CHECK(Store2->GetTotalRequestCount() == 0);
		Store0->ExecuteAsync();

		// Check that only Value0 and Value1 are requested from Store1.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 1);
		CHECK(Store2->GetTotalRequestCount() == 0);
		REQUIRE(Store1->GetGetRequests().Num() == 1);
		const FCacheGetRequest& Request1 = Store1->GetGetRequests()[0];
		CHECK(Request1.Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Request1.Policy.GetValuePolicy(Id0) == ECachePolicy::Local);
		CHECK(Request1.Policy.GetValuePolicy(Id2) == ECachePolicy::None);
		CHECK(Request1.Policy.GetValuePolicies().Num() == 2);
		Store1->ExecuteAsync();

		// Execute stores to Store0 and Store2.
		Store0->ExecuteAsync();
		Store2->ExecuteAsync();

		// Wait to ensure that the counts checked below are final.
		Owner.Wait();

		// Check that the complete record was put to Store0 and Store2.
		REQUIRE(Store0->GetPutRequests().Num() == 1);
		REQUIRE(Store2->GetPutRequests().Num() == 1);
		CHECK(Algo::AllOf(Store0->GetPutRequests()[0].Record.GetValues(), &FValue::HasData));
		CHECK(Algo::AllOf(Store2->GetPutRequests()[0].Record.GetValues(), &FValue::HasData));

		// Check that the stores are not accessed again.
		CHECK(Store0->GetTotalRequestCount() == 2);
		CHECK(Store1->GetTotalRequestCount() == 1);
		CHECK(Store2->GetTotalRequestCount() == 1);
	}
}

TEST_CASE("DerivedData::Cache::Hierarchy::StopPutStoreOnWritableStore", "[DerivedData]")
{
	ICacheStoreOwner* StoreOwner = nullptr;
	TUniquePtr<ICache> Hierarchy(CreateCacheStoreHierarchy(StoreOwner));

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateHierarchyTestValue(0));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2}))};

	SECTION("Put on a writable store with StopPutStore does not propagate to later stores")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store | ECacheStoreFlags::StopPutStore, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);

		FRequestOwner Owner(EPriority::Normal);
		Hierarchy->Put({{{TEXTVIEW("StopPutStore")}, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		// The put is dispatched to Store0 first.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 0);

		Store0->ExecuteAsync();
		Owner.Wait();

		// Store0 has StopPutStore, so the put must not propagate to Store1.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 0);
		REQUIRE(Store0->GetPutRequests().Num() == 1);
		CHECK(Store1->GetPutRequests().Num() == 0);
	}

	SECTION("Put on a writable store without StopPutStore propagates to later stores")
	{
		// Sanity check: with the same hierarchy shape but no StopPutStore on Store0, the put should propagate.
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);

		FRequestOwner Owner(EPriority::Normal);
		Hierarchy->Put({{{TEXTVIEW("PropagatePut")}, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 0);

		Store0->ExecuteAsync();
		Store1->ExecuteAsync();
		Owner.Wait();

		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 1);
		REQUIRE(Store0->GetPutRequests().Num() == 1);
		REQUIRE(Store1->GetPutRequests().Num() == 1);
	}
}

TEST_CASE("DerivedData::Cache::Hierarchy::BlockingRequestOwner", "[DerivedData]")
{
	ICacheStoreOwner* StoreOwner = nullptr;
	TUniquePtr<ICache> Hierarchy(CreateCacheStoreHierarchy(StoreOwner));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async | ETestCacheStoreFlags::Wait);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), *StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2, 3}))};

	SECTION("Owner has correct request barriers in place when requests are created within a blocking operation")
	{
		FRequestOwner Owner(EPriority::Blocking);
		Hierarchy->GetValue({{{TEXTVIEW("Get")}, Key, ECachePolicy::Default, 12345}}, Owner, [](FCacheGetValueResponse&& Response)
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

namespace HierarchyMemoryCacheTest
{

struct FMemoryCacheFixture
{
	ICacheStoreOwner* Owner = nullptr;
	IMemoryCacheStore* MemoryCache = nullptr;
	TUniquePtr<ICache> RootCache;

	FMemoryCacheFixture()
	{
		RootCache.Reset(CreateCacheStoreHierarchy(Owner, MemoryCache));
	}
};

static bool MemoryCacheHasValue(IMemoryCacheStore& MemoryCache, const FCacheKey& Key)
{
	bool bFound = false;
	FRequestOwner Owner(EPriority::Blocking);
	MemoryCache.GetValue({{{TEXTVIEW("VerifyMemoryCache")}, Key, ECachePolicy::Default}}, Owner,
		[&bFound](FCacheGetValueResponse&& Response)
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
		[&bFound](FCacheGetResponse&& Response)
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
		CHECK(Store0->GetGetValueRequests().Num() == 0);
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
		CHECK(Store0->GetGetValueRequests().Num() == 1);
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

[[nodiscard]] static ICacheEx* CreateVerifyTestCache(ECacheVerifyPolicy Policy = DefaultCacheVerifyPolicy)
{
	FCacheKeyFilter MatchAllFilter = FCacheKeyFilter::Parse(nullptr, nullptr, nullptr, 100.0f);
	ICacheStoreOwner* Owner = nullptr;
	ICacheEx* Cache = CreateCacheStoreHierarchy(Owner);
	Cache->Verify(MatchAllFilter, Policy, {});
	return Cache;
}

TEST_CASE("DerivedData::Cache::Hierarchy::Verify::HitNoForward", "[DerivedData]")
{
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache());

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateHierarchyTestValue(0));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({1, 2, 3, 4}))};

	Store0->AddRecord(Key, {Value0});

	FRequestOwner Owner(EPriority::Normal);
	bool bCompleted = false;
	EStatus CompletedStatus = EStatus::Error;
	FCacheRecordBuilder Builder(Key);
	Builder.AddValue(Value0);
	Cache->Put({{{TEXTVIEW("VerifyHit")}, Builder.Build(), ECachePolicy::Default}}, Owner,
		[&bCompleted, &CompletedStatus](FCachePutResponse&& Response)
		{
			bCompleted = true;
			CompletedStatus = Response.Status;
		});

	// Verify should have issued exactly one meta Get to Store0 (no Put yet).
	CHECK(Store0->GetGetRequests().Num() == 1);
	CHECK(Store0->GetPutRequests().Num() == 0);
	CHECK(EnumHasAllFlags(Store0->GetGetRequests()[0].Policy.GetRecordPolicy(), ECachePolicy::SkipData));
	CHECK_FALSE(bCompleted);

	Store0->ExecuteAsync();
	Owner.Wait();

	// Matching meta -> no data Get, no Put, and OnComplete fires with Ok.
	CHECK(Store0->GetGetRequests().Num() == 1);
	CHECK(Store0->GetPutRequests().Num() == 0);
	CHECK(bCompleted);
	CHECK(CompletedStatus == EStatus::Ok);
}

TEST_CASE("DerivedData::Cache::Hierarchy::Verify::MismatchNoFix", "[DerivedData]")
{
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache());

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId ValueOld(Id0, CreateHierarchyTestValue(1));
	const FValueWithId ValueNew(Id0, CreateHierarchyTestValue(2));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({5, 6, 7, 8}))};

	Store0->AddRecord(Key, {ValueOld});

	FRequestOwner Owner(EPriority::Normal);
	bool bCompleted = false;
	EStatus CompletedStatus = EStatus::Error;
	FCacheRecordBuilder Builder(Key);
	Builder.AddValue(ValueNew);
	Cache->Put({{{TEXTVIEW("VerifyMismatch")}, Builder.Build(), ECachePolicy::Default}}, Owner,
		[&bCompleted, &CompletedStatus](FCachePutResponse&& Response)
		{
			bCompleted = true;
			CompletedStatus = Response.Status;
		});

	// First a meta-only Get; data must be fetched after the mismatch is detected.
	REQUIRE(Store0->GetGetRequests().Num() == 1);
	CHECK(EnumHasAllFlags(Store0->GetGetRequests()[0].Policy.GetRecordPolicy(), ECachePolicy::SkipData));

	Store0->ExecuteAsync();

	// After the meta Get completes with a mismatching hash, verify requests the full data.
	REQUIRE(Store0->GetGetRequests().Num() == 2);
	CHECK_FALSE(EnumHasAllFlags(Store0->GetGetRequests()[1].Policy.GetRecordPolicy(), ECachePolicy::SkipData));

	{
		CHECK_LOG_SCOPE(LogDerivedDataCache, Error, "Verify: Value ce8f15881282a4001982e3a7 has hash f03bf86f79d121cbfd774dec4a65912e99f5f17c in the newly generated data and hash c610e85212d0697cb161d4ba431ba603f273feee in the cache for Test/5c8f09cfd74330a20726faee4f2173ced180e3f5 from 'VerifyMismatch'.");
		Store0->ExecuteAsync();
	}

	Owner.Wait();

	// Without OverwriteIfDiffers, no Put is forwarded.
	CHECK(Store0->GetPutRequests().Num() == 0);
	CHECK(bCompleted);
	CHECK(CompletedStatus == EStatus::Ok);
}

TEST_CASE("DerivedData::Cache::Hierarchy::Verify::MismatchWithFix", "[DerivedData]")
{
	CHECK_LOG_SCOPE(LogDerivedDataCache, Display, "Verify: Any record or value that differs will be overwritten.");

	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(ECacheVerifyPolicy::OverwriteIfDiffers));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId ValueOld(Id0, CreateHierarchyTestValue(3));
	const FValueWithId ValueNew(Id0, CreateHierarchyTestValue(4));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({9, 0, 1, 2}))};

	Store0->AddRecord(Key, {ValueOld});

	FRequestOwner Owner(EPriority::Normal);
	bool bCompleted = false;
	EStatus CompletedStatus = EStatus::Error;
	FCacheRecordBuilder Builder(Key);
	Builder.AddValue(ValueNew);
	Cache->Put({{{TEXTVIEW("VerifyMismatchFix")}, Builder.Build(), ECachePolicy::Default}}, Owner,
		[&bCompleted, &CompletedStatus](FCachePutResponse&& Response)
		{
			bCompleted = true;
			CompletedStatus = Response.Status;
		});

	// Meta Get, then data Get after mismatch on hash.
	Store0->ExecuteAsync();
	{
		CHECK_LOG_SCOPE(LogDerivedDataCache, Display, "Verify: Writing newly generated data to the cache for Test/f5dc0894ffa579f76a21ab16681eccf6f5395c1c from 'VerifyMismatchFix'.");
		Store0->ExecuteAsync();
	}

	// After the full data Get reveals the difference, verify forwards an overwriting Put.
	REQUIRE(Store0->GetPutRequests().Num() == 1);
	const FCachePutRequest& ForwardedPut = Store0->GetPutRequests()[0];
	CHECK_FALSE(EnumHasAnyFlags(ForwardedPut.Policy.GetRecordPolicy(), ECachePolicy::Query));

	Store0->ExecuteAsync();
	Owner.Wait();

	CHECK(bCompleted);
	CHECK(CompletedStatus == EStatus::Ok);
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
