// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Algo/AllOf.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestOwner.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TestCacheStore.h"
#include "TestHarness.h"
#include "Tests/WarnFilterScope.h"

#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

namespace UE::DerivedData
{

ICacheEx* CreateCache();
ICacheEx* CreateCacheStoreHierarchy();

struct FCacheToTest
{
	const ANSICHAR* Name;
	ICacheEx* (*Create)();
};

static constexpr FCacheToTest GCachesToTest[] =
{
	//{"Cache", &CreateCache},
	{"Hierarchy", &CreateCacheStoreHierarchy},
};

[[nodiscard]] static FValue CreateTestValue(uint32 Value)
{
	return FValue::Compress(FSharedBuffer::MakeView(MakeMemoryView<uint32>({Value})));
}

[[nodiscard]] static ICacheEx* CreateVerifyTestCache(const FCacheToTest& CacheToTest, ECacheVerifyPolicy Policy = DefaultCacheVerifyPolicy)
{
	FCacheKeyFilter MatchAllFilter = FCacheKeyFilter::Parse(nullptr, nullptr, nullptr, 100.0f);
	ICacheEx* Cache = CacheToTest.Create();
	Cache->Verify(MatchAllFilter, Policy, {});
	return Cache;
}

TEST_CASE("DerivedData::Cache::PartialRecordPropagation", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueId Id1 = FValueId::FromName("1");
	const FValueId Id2 = FValueId::FromName("2");
	const FValueWithId Value0(Id0, CreateTestValue(0));
	const FValueWithId Value1(Id1, CreateTestValue(1));
	const FValueWithId Value2(Id2, CreateTestValue(2));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2}))};

	Store0->AddRecord(Key, {Value0, Value1.RemoveData(), Value2.RemoveData()});
	Store1->AddRecord(Key, {Value0, Value1, Value2.RemoveData()});
	Store2->AddRecord(Key, {Value0, Value1, Value2});

	FCacheRecordPolicyBuilder PolicyBuilder(ECachePolicy::Default);
	PolicyBuilder.AddValuePolicy(Id0, ECachePolicy::Local);

	FRequestOwner Owner(EPriority::Normal);
	Cache->Get({{{TEXTVIEW("PropagatePartial")}, Key, PolicyBuilder.Build(), 12345}}, Owner, [](FCacheGetResponse&& Response)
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

TEST_CASE("DerivedData::Cache::PartialNonDeterministicRecordPropagation", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueId Id1 = FValueId::FromName("1");
	const FValueId Id2 = FValueId::FromName("2");
	const FValueWithId Value0(Id0, CreateTestValue(0));
	const FValueWithId Value1(Id1, CreateTestValue(1));
	const FValueWithId Value2(Id2, CreateTestValue(2));
	const FValueWithId Value0Diff(Id0, CreateTestValue(3));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2, 3}))};

	SECTION("Store is requeried if its response contains differing values that were not queried initially")
	{
		Store0->AddRecord(Key, {Value0, Value1.RemoveData(), Value2});
		Store1->AddRecord(Key, {Value0Diff, Value1, Value2.RemoveData()});
		Store2->AddRecord(Key, {Value0Diff, Value1, Value2});

		FCacheRecordPolicyBuilder PolicyBuilder(ECachePolicy::Default);
		PolicyBuilder.AddValuePolicy(Id0, ECachePolicy::Local);

		FRequestOwner Owner(EPriority::Normal);
		Cache->Get({{{TEXTVIEW("PropagatePartial")}, Key, PolicyBuilder.Build(), 12345}}, Owner, [&Id0, &Value0Diff](FCacheGetResponse&& Response)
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
		Cache->Get({{{TEXTVIEW("PropagatePartial")}, Key, PolicyBuilder.Build(), 12345}}, Owner, [&Id0, &Value0Diff](FCacheGetResponse&& Response)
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

TEST_CASE("DerivedData::Cache::StopPutStore", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateTestValue(0));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2}))};

	SECTION("Put on a writable store with StopPutStore does not propagate to later stores")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store | ECacheStoreFlags::StopPutStore, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->Put({{{TEXTVIEW("StopPutStore")}, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner, [](FCachePutResponse&& Response)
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
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->Put({{{TEXTVIEW("PropagatePut")}, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner, [](FCachePutResponse&& Response)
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

	SECTION("Put probes a read-only StopPutStore store and does not write past a hit")
	{
		ITestCacheStore* ReadOnly = CreateTestCacheStore(TEXT("ReadOnly"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::StopPutStore, ETestCacheStoreFlags::Async);
		ITestCacheStore* Writable = CreateTestCacheStore(TEXT("Writable"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		ReadOnly->AddRecord(Key, {Value0});

		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->Put({{{TEXTVIEW("StopPutStoreHit")}, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		// The put first issues an existence get to the read-only store and does not write to it.
		CHECK(ReadOnly->GetGetRequests().Num() == 1);
		CHECK(ReadOnly->GetPutRequests().Num() == 0);
		CHECK(Writable->GetTotalRequestCount() == 0);

		ReadOnly->ExecuteAsync();
		Owner.Wait();

		// The record was already present in the read-only store, so the put must not reach the writable store.
		CHECK(ReadOnly->GetGetRequests().Num() == 1);
		CHECK(ReadOnly->GetPutRequests().Num() == 0);
		CHECK(Writable->GetTotalRequestCount() == 0);
	}

	SECTION("Put propagates past a read-only StopPutStore store on a miss")
	{
		// The read-only store does not contain the record, so the existence get misses and the put must proceed to
		// the writable store.
		ITestCacheStore* ReadOnly = CreateTestCacheStore(TEXT("ReadOnly"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::StopPutStore, ETestCacheStoreFlags::Async);
		ITestCacheStore* Writable = CreateTestCacheStore(TEXT("Writable"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->Put({{{TEXTVIEW("StopPutStoreMiss")}, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		CHECK(ReadOnly->GetGetRequests().Num() == 1);
		CHECK(Writable->GetTotalRequestCount() == 0);

		ReadOnly->ExecuteAsync(); // Miss on the read-only store; the put descends to the writable store.
		Writable->ExecuteAsync();
		Owner.Wait();

		// The record was not present in the read-only store, so the put must reach the writable store.
		CHECK(ReadOnly->GetGetRequests().Num() == 1);
		CHECK(ReadOnly->GetPutRequests().Num() == 0);
		REQUIRE(Writable->GetPutRequests().Num() == 1);
	}

	SECTION("PutValue probes a read-only StopPutStore store and does not write past a hit")
	{
		// The value path shares the same probe logic as the record path; a hit likewise stops propagation.
		ITestCacheStore* ReadOnly = CreateTestCacheStore(TEXT("ReadOnly"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::StopPutStore, ETestCacheStoreFlags::Async);
		ITestCacheStore* Writable = CreateTestCacheStore(TEXT("Writable"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		ReadOnly->AddValue(Key, Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->PutValue({{{TEXTVIEW("StopPutStoreValueHit")}, Key, Value0, ECachePolicy::Default, 12345}}, Owner, [](FCachePutValueResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		CHECK(ReadOnly->GetGetValueRequests().Num() == 1);
		CHECK(Writable->GetTotalRequestCount() == 0);

		ReadOnly->ExecuteAsync();
		Owner.Wait();

		// The value was already present in the read-only store, so the put must not reach the writable store.
		CHECK(ReadOnly->GetGetValueRequests().Num() == 1);
		CHECK(ReadOnly->GetPutValueRequests().Num() == 0);
		CHECK(Writable->GetTotalRequestCount() == 0);
	}
}

TEST_CASE("DerivedData::Cache::StopGetStore", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateTestValue(0));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({3, 4, 5}))};

	// Data retrieved from a store with StopGetStore is never stored to later stores, though it is still back-filled
	// to earlier stores. Without the flag, a hit is also speculatively stored forward to later local stores (later
	// remote stores are always skipped).

	SECTION("A record get hit on a StopGetStore store is back-filled but not forwarded")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store | ECacheStoreFlags::StopGetStore, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		Store1->AddRecord(Key, {Value0});

		FRequestOwner Owner(EPriority::Normal);
		Cache->Get({{{TEXTVIEW("StopGetStore")}, Key, ECachePolicy::Default, 12345}}, Owner, [](FCacheGetResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
			CHECK(Response.Record.GetValues().Num() == 1);
			CHECK(Algo::AllOf(Response.Record.GetValues(), &FValue::HasData));
		});

		Store0->ExecuteAsync(); // Miss; the get descends to Store1.
		Store1->ExecuteAsync(); // Hit on the StopGetStore store.
		Store0->ExecuteAsync(); // Flush the back-fill put to the earlier store.
		Owner.Wait();

		// The record is back-filled to the earlier store but not forwarded past the StopGetStore store.
		REQUIRE(Store0->GetPutRequests().Num() == 1);
		CHECK(Store1->GetGetRequests().Num() == 1);
		CHECK(Store2->GetTotalRequestCount() == 0);
	}

	SECTION("A record get hit without StopGetStore is stored to later local stores")
	{
		// Sanity check: without StopGetStore on Store1, the retrieved record is stored both back to the earlier
		// store and forward to the later local store.
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		Store1->AddRecord(Key, {Value0});

		FRequestOwner Owner(EPriority::Normal);
		Cache->Get({{{TEXTVIEW("PropagateGetStore")}, Key, ECachePolicy::Default, 12345}}, Owner, [](FCacheGetResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		Store0->ExecuteAsync(); // Miss; the get descends to Store1.
		Store1->ExecuteAsync(); // Hit; the record is queued to store to both the earlier and later stores.
		Store0->ExecuteAsync(); // Flush the back-fill put to the earlier store.
		Store2->ExecuteAsync(); // Flush the forward put to the later store.
		Owner.Wait();

		REQUIRE(Store0->GetPutRequests().Num() == 1);
		CHECK(Store1->GetGetRequests().Num() == 1);
		CHECK(Store2->GetGetRequests().Num() == 0);
		REQUIRE(Store2->GetPutRequests().Num() == 1);
	}

	SECTION("A value get hit on a StopGetStore store is back-filled but not forwarded")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store | ECacheStoreFlags::StopGetStore, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		Store1->AddValue(Key, Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->GetValue({{{TEXTVIEW("StopGetStoreValue")}, Key, ECachePolicy::Default, 12345}}, Owner, [](FCacheGetValueResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
			CHECK(Response.Value.HasData());
		});

		Store0->ExecuteAsync(); // Miss; the get descends to Store1.
		Store1->ExecuteAsync(); // Hit on the StopGetStore store.
		Store0->ExecuteAsync(); // Flush the back-fill put to the earlier store.
		Owner.Wait();

		// The value is back-filled to the earlier store but not forwarded past the StopGetStore store.
		REQUIRE(Store0->GetPutValueRequests().Num() == 1);
		CHECK(Store1->GetGetValueRequests().Num() == 1);
		CHECK(Store2->GetTotalRequestCount() == 0);
	}

	SECTION("A value get hit without StopGetStore is stored to later local stores")
	{
		// Sanity check: without StopGetStore on Store1, the retrieved value is stored both back to the earlier
		// store and forward to the later local store.
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		Store1->AddValue(Key, Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->GetValue({{{TEXTVIEW("PropagateGetStoreValue")}, Key, ECachePolicy::Default, 12345}}, Owner, [](FCacheGetValueResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		Store0->ExecuteAsync(); // Miss; the get descends to Store1.
		Store1->ExecuteAsync(); // Hit; the value is queued to store to both the earlier and later stores.
		Store0->ExecuteAsync(); // Flush the back-fill put to the earlier store.
		Store2->ExecuteAsync(); // Flush the forward put to the later store.
		Owner.Wait();

		REQUIRE(Store0->GetPutValueRequests().Num() == 1);
		CHECK(Store1->GetGetValueRequests().Num() == 1);
		CHECK(Store2->GetGetValueRequests().Num() == 0);
		REQUIRE(Store2->GetPutValueRequests().Num() == 1);
	}
}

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

TEST_CASE("DerivedData::Cache::GetMissQueriesAllStores", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({9, 9, 9}))};

	FRequestOwner Owner(EPriority::Normal);
	EStatus Status = EStatus::Ok;
	Cache->GetValue({{{TEXTVIEW("Miss")}, Key, ECachePolicy::Default, 12345}}, Owner,
		[&Status](FCacheGetValueResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			Status = Response.Status;
		});

	Store0->ExecuteAsync(); // Miss; the get descends to Store1.
	Store1->ExecuteAsync(); // Miss; no store further along the hierarchy remains.
	Owner.Wait();

	// A miss in every store queries each store once, in order, and completes with an error.
	CHECK(Status == EStatus::Error);
	CHECK(Store0->GetGetValueRequests().Num() == 1);
	CHECK(Store1->GetGetValueRequests().Num() == 1);
	CHECK(Store0->GetPutValueRequests().Num() == 0);
	CHECK(Store1->GetPutValueRequests().Num() == 0);
}

TEST_CASE("DerivedData::Cache::QueryStoreFlags", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateTestValue(0));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({2, 4, 6}))};

	SECTION("Get skips a write-only store")
	{
		ITestCacheStore* WriteOnly = CreateTestCacheStore(TEXT("WriteOnly"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
		ITestCacheStore* Readable = CreateTestCacheStore(TEXT("Readable"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		WriteOnly->AddRecord(Key, {Value0});

		FRequestOwner Owner(EPriority::Normal);
		EStatus Status = EStatus::Ok;
		Cache->Get({{{TEXTVIEW("SkipWriteOnly")}, Key, ECachePolicy::Default, 12345}}, Owner,
			[&Status](FCacheGetResponse&& Response) { Status = Response.Status; });

		Readable->ExecuteAsync();
		Owner.Wait();

		CHECK(Status == EStatus::Error);
		CHECK(WriteOnly->GetGetRequests().Num() == 0);
		CHECK(Readable->GetGetRequests().Num() == 1);
	}

	SECTION("Put skips a read-only store")
	{
		ITestCacheStore* ReadOnly = CreateTestCacheStore(TEXT("ReadOnly"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query, ETestCacheStoreFlags::Async);
		ITestCacheStore* Writable = CreateTestCacheStore(TEXT("Writable"), StoreOwner, ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);

		FRequestOwner Owner(EPriority::Normal);
		Cache->Put({{{TEXTVIEW("SkipReadOnly")}, RecordBuilder.Build(), ECachePolicy::Default, 12345}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});

		Writable->ExecuteAsync();
		Owner.Wait();

		CHECK(ReadOnly->GetTotalRequestCount() == 0);
		REQUIRE(Writable->GetPutRequests().Num() == 1);
	}
}

TEST_CASE("DerivedData::Cache::LocalRemoteFlags", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	ITestCacheStore* Local = CreateTestCacheStore(TEXT("Local"), StoreOwner,
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
	ITestCacheStore* Remote = CreateTestCacheStore(TEXT("Remote"), StoreOwner,
		ECacheStoreFlags::Remote | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateTestValue(0));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({7, 7, 7}))};

	const auto MakeRecord = [&Key, &Value0]
	{
		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Value0);
		return RecordBuilder.Build();
	};

	const auto PutRecord = [&Cache, &MakeRecord, &Key](ECachePolicy Policy)
	{
		FRequestOwner Owner(EPriority::Blocking);
		Cache->Put({{{TEXTVIEW("PutRecord")}, MakeRecord(), Policy, 12345}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});
		Owner.Wait();
	};

	const auto GetRecordStatus = [&Cache, &Key](ECachePolicy Policy)
	{
		FRequestOwner Owner(EPriority::Blocking);
		EStatus Status = EStatus::Ok;
		Cache->Get({{{TEXTVIEW("GetRecord")}, Key, Policy, 12345}}, Owner, [&Status](FCacheGetResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			Status = Response.Status;
		});
		Owner.Wait();
		return Status;
	};

	const auto PutValueWithPolicy = [&Cache, &Key, &Value0](ECachePolicy Policy)
	{
		FRequestOwner Owner(EPriority::Blocking);
		Cache->PutValue({{{TEXTVIEW("PutValue")}, Key, Value0, Policy, 12345}}, Owner, [](FCachePutValueResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			CHECK(Response.Status == EStatus::Ok);
		});
		Owner.Wait();
	};

	const auto GetValueStatus = [&Cache, &Key](ECachePolicy Policy)
	{
		FRequestOwner Owner(EPriority::Blocking);
		EStatus Status = EStatus::Ok;
		Cache->GetValue({{{TEXTVIEW("GetValue")}, Key, Policy, 12345}}, Owner, [&Status](FCacheGetValueResponse&& Response)
		{
			CHECK(Response.UserData == 12345);
			Status = Response.Status;
		});
		Owner.Wait();
		return Status;
	};

	SECTION("A record put restricted to Local is stored to and read from the local store only")
	{
		PutRecord(ECachePolicy::Local);

		CHECK(Local->GetPutRequests().Num() == 1);
		CHECK(Remote->GetTotalRequestCount() == 0);
		CHECK_FALSE(Local->FindRecord(Key).IsEmpty());
		CHECK(Remote->FindRecord(Key).IsEmpty());

		CHECK(GetRecordStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetRecordStatus(ECachePolicy::Remote) == EStatus::Error);
		CHECK(Remote->GetGetRequests().Num() == 1);
	}

	SECTION("A record put restricted to Remote is stored to and read from the remote store only")
	{
		PutRecord(ECachePolicy::Remote);

		CHECK(Remote->GetPutRequests().Num() == 1);
		CHECK(Local->GetTotalRequestCount() == 0);
		CHECK_FALSE(Remote->FindRecord(Key).IsEmpty());
		CHECK(Local->FindRecord(Key).IsEmpty());

		CHECK(GetRecordStatus(ECachePolicy::Remote) == EStatus::Ok);
		CHECK(GetRecordStatus(ECachePolicy::Local) == EStatus::Error);
		CHECK(Local->GetGetRequests().Num() == 1);
	}

	SECTION("A record put with the default policy is stored to both")
	{
		PutRecord(ECachePolicy::Default);

		CHECK(Local->GetPutRequests().Num() == 1);
		CHECK(Remote->GetPutRequests().Num() == 1);
		CHECK_FALSE(Local->FindRecord(Key).IsEmpty());
		CHECK_FALSE(Remote->FindRecord(Key).IsEmpty());

		CHECK(GetRecordStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetRecordStatus(ECachePolicy::Remote) == EStatus::Ok);
	}

	SECTION("A value put restricted to Local is stored to and read from the local store only")
	{
		PutValueWithPolicy(ECachePolicy::Local);

		CHECK(Local->GetPutValueRequests().Num() == 1);
		CHECK(Remote->GetTotalRequestCount() == 0);
		CHECK(Local->FindValue(Key).HasData());
		CHECK_FALSE(Remote->FindValue(Key).HasData());

		CHECK(GetValueStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetValueStatus(ECachePolicy::Remote) == EStatus::Error);
		CHECK(Remote->GetGetValueRequests().Num() == 1);
	}

	SECTION("A value put restricted to Remote is stored to and read from the remote store only")
	{
		PutValueWithPolicy(ECachePolicy::Remote);

		CHECK(Remote->GetPutValueRequests().Num() == 1);
		CHECK(Local->GetTotalRequestCount() == 0);
		CHECK(Remote->FindValue(Key).HasData());
		CHECK_FALSE(Local->FindValue(Key).HasData());

		CHECK(GetValueStatus(ECachePolicy::Remote) == EStatus::Ok);
		CHECK(GetValueStatus(ECachePolicy::Local) == EStatus::Error);
		CHECK(Local->GetGetValueRequests().Num() == 1);
	}

	SECTION("A value put with the default policy is stored to both")
	{
		PutValueWithPolicy(ECachePolicy::Default);

		CHECK(Local->GetPutValueRequests().Num() == 1);
		CHECK(Remote->GetPutValueRequests().Num() == 1);
		CHECK(Local->FindValue(Key).HasData());
		CHECK(Remote->FindValue(Key).HasData());

		CHECK(GetValueStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetValueStatus(ECachePolicy::Remote) == EStatus::Ok);
	}
}

TEST_CASE("DerivedData::Cache::RecoverValueData", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	const FValueId Id0 = FValueId::FromName("0");
	const FValueId Id1 = FValueId::FromName("1");
	const FValueWithId Value0(Id0, CreateTestValue(0x50));
	const FValueWithId Value1(Id1, CreateTestValue(0x51));
	const FCacheKey KeyA{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({60, 61, 62}))};
	const FCacheKey KeyB{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({63, 64, 65}))};

	SECTION("Value data written under a different key is recovered from a later store")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		Store0->AddRecord(KeyA, {Value0, Value1.RemoveData()});
		Store1->AddRecord(KeyA, {Value0, Value1.RemoveData()});
		Store1->AddRecord(KeyB, {Value1});
		REQUIRE(Store1->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));
		REQUIRE(!Store0->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));

		FRequestOwner Owner(EPriority::Blocking);
		EStatus Status = EStatus::Error;
		Cache->Get({{{TEXTVIEW("RecoverAcrossKeys")}, KeyA, ECachePolicy::Default, 12345}}, Owner,
			[&Status](FCacheGetResponse&& Response)
			{
				CHECK(Response.UserData == 12345);
				CHECK(Response.Record.GetValues().Num() == 2);
				CHECK(Algo::AllOf(Response.Record.GetValues(), &FValue::HasData));
				Status = Response.Status;
			});
		Owner.Wait();

		CHECK(Status == EStatus::Ok);

		CHECK(Store0->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));
		CHECK(Algo::AllOf(Store0->FindRecord(KeyA), &FValue::HasData));
	}
}

namespace ReplayTest
{

/** Decodes every recorded batch back into typed requests and responses for inspection. */
struct FRecordedReplay final : public ICacheReplayReader
{
	TArray<FCachePutRequest> PutRequests;
	TArray<FCachePutResponse> PutResponses;
	TArray<FCacheGetRequest> GetRequests;
	TArray<FCacheGetResponse> GetResponses;
	TArray<FCachePutValueRequest> PutValueRequests;
	TArray<FCachePutValueResponse> PutValueResponses;
	TArray<FCacheGetValueRequest> GetValueRequests;
	TArray<FCacheGetValueResponse> GetValueResponses;
	TArray<FCacheGetChunkRequest> GetChunkRequests;
	TArray<FCacheGetChunkResponse> GetChunkResponses;
	int32 BatchCount = 0;

	void Read(TConstArrayView<FCachePutRequest> Requests, TConstArrayView<FCachePutResponse> Responses, EPriority) final
	{
		PutRequests.Append(Requests);
		PutResponses.Append(Responses);
	}

	void Read(TConstArrayView<FCacheGetRequest> Requests, TConstArrayView<FCacheGetResponse> Responses, EPriority) final
	{
		GetRequests.Append(Requests);
		GetResponses.Append(Responses);
	}

	void Read(TConstArrayView<FCachePutValueRequest> Requests, TConstArrayView<FCachePutValueResponse> Responses, EPriority) final
	{
		PutValueRequests.Append(Requests);
		PutValueResponses.Append(Responses);
	}

	void Read(TConstArrayView<FCacheGetValueRequest> Requests, TConstArrayView<FCacheGetValueResponse> Responses, EPriority) final
	{
		GetValueRequests.Append(Requests);
		GetValueResponses.Append(Responses);
	}

	void Read(TConstArrayView<FCacheGetChunkRequest> Requests, TConstArrayView<FCacheGetChunkResponse> Responses, EPriority) final
	{
		GetChunkRequests.Append(Requests);
		GetChunkResponses.Append(Responses);
	}
};

/** A replay writer that round-trips each batch through the real serialization into a FRecordedReplay. */
class FMockReplayWriter final : public ICacheReplayWriter
{
public:
	explicit FMockReplayWriter(FRecordedReplay& InRecorded)
		: Recorded(InRecorded)
	{
	}

	void SerializeBatch(const FCbWriter& Batch) final
	{
		++Recorded.BatchCount;
		Recorded.SerializeBatch(Batch.Save().AsObject());
	}

private:
	FRecordedReplay& Recorded;
};

/** A key filter that records every cache key, matching the default behavior used by the replay tests. */
[[nodiscard]] static FCacheKeyFilter ReplayMatchAllKeyFilter()
{
	return FCacheKeyFilter::Parse(nullptr, nullptr, nullptr, 100.0f);
}

/** Suppresses the verbose verify log output so the verify replay test is not coupled to exact log strings. */
[[nodiscard]] static FWarnFilterScope FilterVerifyLogs()
{
	return FWarnFilterScope([](const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)
	{
		return Category == "LogDerivedDataCache" &&
			(Verbosity == ELogVerbosity::Display || Verbosity == ELogVerbosity::Warning);
	});
}

} // ReplayTest

TEST_CASE("DerivedData::Cache::Replay::RecordsPutAndGet", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueWithId Value0(FValueId::FromName("0"), CreateTestValue(0xA1));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({1, 1, 1}))};

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	// Put records one batch with the original request and the final response.
	{
		FCacheRecordBuilder Builder(Key);
		Builder.AddValue(Value0);
		FRequestOwner Owner(EPriority::Normal);
		Cache->Put({{{TEXTVIEW("ReplayPut")}, Builder.Build(), ECachePolicy::Default}}, Owner, [](FCachePutResponse&&) {});
		Store0->ExecuteAsync();
		Owner.Wait();
	}

	REQUIRE(Recorded.PutRequests.Num() == 1);
	CHECK(Recorded.PutRequests[0].Record.GetKey() == Key);
	REQUIRE(Recorded.PutResponses.Num() == 1);
	CHECK(Recorded.PutResponses[0].Status == EStatus::Ok);

	// Get records one batch. The internal memory-cache query and the back-fill puts are not recorded.
	{
		FRequestOwner Owner(EPriority::Normal);
		Cache->Get({{{TEXTVIEW("ReplayGet")}, Key, ECachePolicy::Default}}, Owner, [](FCacheGetResponse&&) {});
		Store0->ExecuteAsync();
		Owner.Wait();
	}

	REQUIRE(Recorded.GetRequests.Num() == 1);
	CHECK(Recorded.GetRequests[0].Key == Key);
	REQUIRE(Recorded.GetResponses.Num() == 1);
	CHECK(Recorded.GetResponses[0].Status == EStatus::Ok);

	TUniquePtr<ICacheReplayWriter> Stopped = Cache->StopReplay();
	CHECK(Stopped.IsValid());
}

TEST_CASE("DerivedData::Cache::Replay::RecordsPutValueAndGetValueAndChunks", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({2, 2, 2}))};
	const FValue Value = CreateTestValue(0x1234);

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	{
		FRequestOwner Owner(EPriority::Normal);
		Cache->PutValue({{{TEXTVIEW("ReplayPutValue")}, Key, Value}}, Owner, [](FCachePutValueResponse&&) {});
		Store0->ExecuteAsync();
		Owner.Wait();
	}

	REQUIRE(Recorded.PutValueRequests.Num() == 1);
	CHECK(Recorded.PutValueRequests[0].Key == Key);
	REQUIRE(Recorded.PutValueResponses.Num() == 1);
	CHECK(Recorded.PutValueResponses[0].Status == EStatus::Ok);

	{
		FRequestOwner Owner(EPriority::Normal);
		Cache->GetValue({{{TEXTVIEW("ReplayGetValue")}, Key, ECachePolicy::Default}}, Owner, [](FCacheGetValueResponse&&) {});
		Store0->ExecuteAsync();
		Owner.Wait();
	}

	REQUIRE(Recorded.GetValueRequests.Num() == 1);
	CHECK(Recorded.GetValueRequests[0].Key == Key);
	REQUIRE(Recorded.GetValueResponses.Num() == 1);
	CHECK(Recorded.GetValueResponses[0].Status == EStatus::Ok);

	{
		FRequestOwner Owner(EPriority::Normal);
		Cache->GetChunks({{{TEXTVIEW("ReplayGetChunks")}, Key, FValueId(), 0, MAX_uint64, Value.GetRawHash(), ECachePolicy::Default}},
			Owner, [](FCacheGetChunkResponse&&) {});
		Store0->ExecuteAsync();
		Owner.Wait();
	}

	REQUIRE(Recorded.GetChunkRequests.Num() == 1);
	CHECK(Recorded.GetChunkRequests[0].Key == Key);
	REQUIRE(Recorded.GetChunkResponses.Num() == 1);
	CHECK(Recorded.GetChunkResponses[0].Status == EStatus::Ok);

	Cache->StopReplay();
}

TEST_CASE("DerivedData::Cache::Replay::RecordsRequestsInInputOrder", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueWithId ValueA(FValueId::FromName("0"), CreateTestValue(0xAA));
	const FValueWithId ValueB(FValueId::FromName("0"), CreateTestValue(0xBB));
	const FCacheKey KeyA{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({8, 0, 0}))};
	const FCacheKey KeyB{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({8, 1, 1}))};

	// KeyA (first in the input) resolves only at the deeper store, so it finishes after KeyB (second in the input).
	Store1->AddRecord(KeyA, {ValueA});
	Store0->AddRecord(KeyB, {ValueB});

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	FRequestOwner Owner(EPriority::Normal);
	Cache->Get({
			{{TEXTVIEW("ReplayOrderA")}, KeyA, ECachePolicy::Default},
			{{TEXTVIEW("ReplayOrderB")}, KeyB, ECachePolicy::Default}},
		Owner, [](FCacheGetResponse&&) {});

	Store0->ExecuteAsync(); // KeyB hits here and finishes first; KeyA misses and descends to Store1.
	Store1->ExecuteAsync(); // KeyA hits here and finishes second.
	Owner.Wait();

	// A single recorded batch whose requests are in input order despite the reversed completion order.
	REQUIRE(Recorded.GetRequests.Num() == 2);
	CHECK(Recorded.GetRequests[0].Key == KeyA);
	CHECK(Recorded.GetRequests[1].Key == KeyB);
	REQUIRE(Recorded.GetResponses.Num() == 2);
	CHECK(Recorded.GetResponses[0].Status == EStatus::Ok);
	CHECK(Recorded.GetResponses[1].Status == EStatus::Ok);

	Cache->StopReplay();
}

TEST_CASE("DerivedData::Cache::Replay::SkipsBatchStartedBeforeStartReplay", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueWithId Value0(FValueId::FromName("0"), CreateTestValue(0xB2));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({3, 3, 3}))};
	Store0->AddRecord(Key, {Value0});

	FRecordedReplay Recorded;

	// Begin the Get before replay is active so the batch captures the inactive epoch and never tracks data.
	FRequestOwner Owner(EPriority::Normal);
	Cache->Get({{{TEXTVIEW("ReplayLateStart")}, Key, ECachePolicy::Default}}, Owner, [](FCacheGetResponse&&) {});

	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	Store0->ExecuteAsync();
	Owner.Wait();

	CHECK(Recorded.BatchCount == 0);
	CHECK(Recorded.GetRequests.Num() == 0);

	Cache->StopReplay();
}

TEST_CASE("DerivedData::Cache::Replay::SkipsBatchWhenStoppedDuringExecution", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueWithId Value0(FValueId::FromName("0"), CreateTestValue(0xC3));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({4, 4, 4}))};
	Store0->AddRecord(Key, {Value0});

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	// The batch begins while replay is active, but replay stops before it finishes.
	FRequestOwner Owner(EPriority::Normal);
	Cache->Get({{{TEXTVIEW("ReplayEarlyStop")}, Key, ECachePolicy::Default}}, Owner, [](FCacheGetResponse&&) {});

	TUniquePtr<ICacheReplayWriter> Stopped = Cache->StopReplay();
	CHECK(Stopped.IsValid());

	Store0->ExecuteAsync();
	Owner.Wait();

	CHECK(Recorded.BatchCount == 0);
	CHECK(Recorded.GetRequests.Num() == 0);
}

TEST_CASE("DerivedData::Cache::Replay::RestartUsesNewWriter", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueWithId ValueA(FValueId::FromName("0"), CreateTestValue(0xAA));
	const FValueWithId ValueB(FValueId::FromName("0"), CreateTestValue(0xBB));
	const FValueWithId ValueStraddle(FValueId::FromName("0"), CreateTestValue(0xCC));
	const FCacheKey KeyA{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({5, 0, 0}))};
	const FCacheKey KeyB{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({5, 1, 1}))};
	const FCacheKey KeyStraddle{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({5, 2, 2}))};
	Store0->AddRecord(KeyA, {ValueA});
	Store0->AddRecord(KeyB, {ValueB});
	Store0->AddRecord(KeyStraddle, {ValueStraddle});

	FRecordedReplay Recorded1;
	FRecordedReplay Recorded2;

	// Session 1 records KeyA.
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded1), ReplayMatchAllKeyFilter(), FCacheMethodFilter());
	{
		FRequestOwner Owner(EPriority::Normal);
		Cache->Get({{{TEXTVIEW("ReplayA")}, KeyA, ECachePolicy::Default}}, Owner, [](FCacheGetResponse&&) {});
		Store0->ExecuteAsync();
		Owner.Wait();
	}

	// Begin a batch in session 1 but leave it in flight across the restart.
	FRequestOwner StraddleOwner(EPriority::Normal);
	Cache->Get({{{TEXTVIEW("ReplayStraddle")}, KeyStraddle, ECachePolicy::Default}}, StraddleOwner, [](FCacheGetResponse&&) {});

	Cache->StopReplay();

	// Session 2 records KeyB.
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded2), ReplayMatchAllKeyFilter(), FCacheMethodFilter());
	{
		FRequestOwner Owner(EPriority::Normal);
		Cache->Get({{{TEXTVIEW("ReplayB")}, KeyB, ECachePolicy::Default}}, Owner, [](FCacheGetResponse&&) {});
		Store0->ExecuteAsync();
		Owner.Wait();
	}

	// Finish the straddling batch; it belongs to neither session and must not be recorded.
	Store0->ExecuteAsync();
	StraddleOwner.Wait();

	Cache->StopReplay();

	REQUIRE(Recorded1.GetRequests.Num() == 1);
	CHECK(Recorded1.GetRequests[0].Key == KeyA);

	REQUIRE(Recorded2.GetRequests.Num() == 1);
	CHECK(Recorded2.GetRequests[0].Key == KeyB);
}

TEST_CASE("DerivedData::Cache::Replay::RecordsVerifiedPutWithFix", "[DerivedData]")
{
	using namespace ReplayTest;

	FWarnFilterScope VerifyLogFilter = FilterVerifyLogs();

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest, ECacheVerifyPolicy::OverwriteIfDiffers));
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId ValueOld(Id0, CreateTestValue(0xD4D4));
	const FValueWithId ValueNew(Id0, CreateTestValue(0xE5E5));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({6, 6, 6}))};
	Store0->AddRecord(Key, {ValueOld});

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	FRequestOwner Owner(EPriority::Normal);
	FCacheRecordBuilder Builder(Key);
	Builder.AddValue(ValueNew);
	Cache->Put({{{TEXTVIEW("ReplayVerify")}, Builder.Build(), ECachePolicy::Default}}, Owner, [](FCachePutResponse&&) {});

	// Meta Get, then data Get after the mismatch, then the overwriting forward Put.
	Store0->ExecuteAsync();
	Store0->ExecuteAsync();
	Store0->ExecuteAsync();
	Owner.Wait();

	// The store observes the verify-internal gets and the overwriting put with Query removed.
	CHECK(Store0->GetGetRequests().Num() == 2);
	REQUIRE(Store0->GetPutRequests().Num() == 1);
	CHECK_FALSE(EnumHasAnyFlags(Store0->GetPutRequests()[0].Policy.GetRecordPolicy(), ECachePolicy::Query));

	// The replay hides the internal traffic and records the caller's put with its original policy.
	CHECK(Recorded.GetRequests.Num() == 0);
	REQUIRE(Recorded.PutRequests.Num() == 1);
	CHECK(Recorded.PutRequests[0].Record.GetKey() == Key);
	CHECK(EnumHasAnyFlags(Recorded.PutRequests[0].Policy.GetRecordPolicy(), ECachePolicy::Query));
	REQUIRE(Recorded.PutResponses.Num() == 1);
	CHECK(Recorded.PutResponses[0].Status == EStatus::Ok);

	// The fixed entry matches the request, so the response mirrors it and carries no conflict.
	REQUIRE(Recorded.PutResponses[0].Record.GetValues().Num() == 1);
	CHECK(Recorded.PutResponses[0].Record.GetValues()[0].GetRawHash() == ValueNew.GetRawHash());

	Cache->StopReplay();
}

TEST_CASE("DerivedData::Cache::Replay::RecordsSimulatedVerifyMiss", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest));
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueWithId Value0(FValueId::FromName("0"), CreateTestValue(0xF6));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({7, 7, 7}))};
	Store0->AddRecord(Key, {Value0});

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	// A Get for a key in the verify filter is completed as a simulated miss without any batch reaching a store.
	FRequestOwner Owner(EPriority::Normal);
	EStatus Status = EStatus::Ok;
	Cache->Get({{{TEXTVIEW("ReplayVerifyMiss")}, Key, ECachePolicy::Default}}, Owner,
		[&Status](FCacheGetResponse&& Response) { Status = Response.Status; });
	Owner.Wait();

	CHECK(Status == EStatus::Error);

	// The simulated miss is what the caller observes, so the replay records the get with the
	// caller's key and policy and an Error response, even though no store was queried.
	CHECK(Recorded.BatchCount == 1);
	REQUIRE(Recorded.GetRequests.Num() == 1);
	CHECK(Recorded.GetRequests[0].Key == Key);
	CHECK(Recorded.GetRequests[0].Policy.GetRecordPolicy() == ECachePolicy::Default);
	REQUIRE(Recorded.GetResponses.Num() == 1);
	CHECK(Recorded.GetResponses[0].Status == EStatus::Error);
	CHECK(Store0->GetGetRequests().Num() == 0);

	Cache->StopReplay();
}

TEST_CASE("DerivedData::Cache::Replay::RecordsVerifiedPutConflict", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest, ECacheVerifyPolicy::None));
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId ValueOld(Id0, CreateTestValue(0xA7A7));
	const FValueWithId ValueNew(Id0, CreateTestValue(0xB8B8));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({9, 9, 9}))};
	Store0->AddRecord(Key, {ValueOld});

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	FRequestOwner Owner(EPriority::Normal);
	FCacheRecordBuilder Builder(Key);
	Builder.AddValue(ValueNew);
	EStatus Status = EStatus::Error;
	FIoHash ResponseValueHash;
	Cache->Put({{{TEXTVIEW("ReplayVerifyConflict")}, Builder.Build(), ECachePolicy::Default}}, Owner,
		[&Status, &ResponseValueHash](FCachePutResponse&& Response)
		{
			Status = Response.Status;
			if (Response.Record.GetValues().Num() == 1)
			{
				ResponseValueHash = Response.Record.GetValues()[0].GetRawHash();
			}
		});

	// Meta Get, then data Get after the mismatch. Without OverwriteIfDiffers, no put is forwarded.
	Store0->ExecuteAsync();
	Store0->ExecuteAsync();
	Owner.Wait();

	CHECK(Store0->GetGetRequests().Num() == 2);
	CHECK(Store0->GetPutRequests().Num() == 0);

	// The caller receives the existing record that stays in the cache.
	CHECK(Status == EStatus::Ok);
	CHECK(ResponseValueHash == ValueOld.GetRawHash());

	// The replay records the put with the original request; the response round-trips the conflict.
	CHECK(Recorded.GetRequests.Num() == 0);
	REQUIRE(Recorded.PutRequests.Num() == 1);
	CHECK(Recorded.PutRequests[0].Record.GetKey() == Key);
	REQUIRE(Recorded.PutRequests[0].Record.GetValues().Num() == 1);
	CHECK(Recorded.PutRequests[0].Record.GetValues()[0].GetRawHash() == ValueNew.GetRawHash());
	REQUIRE(Recorded.PutResponses.Num() == 1);
	CHECK(Recorded.PutResponses[0].Status == EStatus::Ok);
	REQUIRE(Recorded.PutResponses[0].Record.GetValues().Num() == 1);
	CHECK(Recorded.PutResponses[0].Record.GetValues()[0].GetRawHash() == ValueOld.GetRawHash());

	Cache->StopReplay();
}

TEST_CASE("DerivedData::Cache::Replay::RecordsVerifiedPutMatch", "[DerivedData]")
{
	using namespace ReplayTest;

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest));
	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueWithId Value0(FValueId::FromName("0"), CreateTestValue(0xC9C9));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({10, 10, 10}))};
	Store0->AddRecord(Key, {Value0});

	FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<FMockReplayWriter>(Recorded), ReplayMatchAllKeyFilter(), FCacheMethodFilter());

	FRequestOwner Owner(EPriority::Normal);
	FCacheRecordBuilder Builder(Key);
	Builder.AddValue(Value0);
	EStatus Status = EStatus::Error;
	Cache->Put({{{TEXTVIEW("ReplayVerifyMatch")}, Builder.Build(), ECachePolicy::Default}}, Owner,
		[&Status](FCachePutResponse&& Response) { Status = Response.Status; });

	// The meta Get matches, so no data Get and no put reach the store.
	Store0->ExecuteAsync();
	Owner.Wait();

	CHECK(Status == EStatus::Ok);
	CHECK(Store0->GetGetRequests().Num() == 1);
	CHECK(Store0->GetPutRequests().Num() == 0);

	// The replay records the put with a response that mirrors the request and carries no conflict.
	CHECK(Recorded.GetRequests.Num() == 0);
	REQUIRE(Recorded.PutRequests.Num() == 1);
	CHECK(Recorded.PutRequests[0].Record.GetKey() == Key);
	REQUIRE(Recorded.PutResponses.Num() == 1);
	CHECK(Recorded.PutResponses[0].Status == EStatus::Ok);
	REQUIRE(Recorded.PutResponses[0].Record.GetValues().Num() == 1);
	CHECK(Recorded.PutResponses[0].Record.GetValues()[0].GetRawHash() == Value0.GetRawHash());

	Cache->StopReplay();
}

TEST_CASE("DerivedData::Cache::Verify::HitNoForward", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId Value0(Id0, CreateTestValue(0));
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
	REQUIRE(Store0->GetGetRequests().Num() == 1);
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

TEST_CASE("DerivedData::Cache::Verify::MismatchNoFix", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId ValueOld(Id0, CreateTestValue(1));
	const FValueWithId ValueNew(Id0, CreateTestValue(2));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({5, 6, 7, 8}))};

	Store0->AddRecord(Key, {ValueOld});

	FRequestOwner Owner(EPriority::Normal);
	bool bCompleted = false;
	EStatus CompletedStatus = EStatus::Error;
	FIoHash ResponseValueHash;
	FCacheRecordBuilder Builder(Key);
	Builder.AddValue(ValueNew);
	Cache->Put({{{TEXTVIEW("VerifyMismatch")}, Builder.Build(), ECachePolicy::Default}}, Owner,
		[&bCompleted, &CompletedStatus, &ResponseValueHash](FCachePutResponse&& Response)
		{
			bCompleted = true;
			CompletedStatus = Response.Status;
			if (Response.Record.GetValues().Num() == 1)
			{
				ResponseValueHash = Response.Record.GetValues()[0].GetRawHash();
			}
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

	// Without OverwriteIfDiffers, no Put is forwarded and the response carries the existing record.
	CHECK(Store0->GetPutRequests().Num() == 0);
	CHECK(bCompleted);
	CHECK(CompletedStatus == EStatus::Ok);
	CHECK(ResponseValueHash == ValueOld.GetRawHash());
}

TEST_CASE("DerivedData::Cache::Verify::MismatchWithFix", "[DerivedData]")
{
	CHECK_LOG_SCOPE(LogDerivedDataCache, Display, "Verify: Any record or value that differs will be overwritten.");

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest, ECacheVerifyPolicy::OverwriteIfDiffers));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::Async);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId ValueOld(Id0, CreateTestValue(3));
	const FValueWithId ValueNew(Id0, CreateTestValue(4));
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
