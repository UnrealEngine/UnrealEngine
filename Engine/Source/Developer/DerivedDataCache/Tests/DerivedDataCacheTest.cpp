// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "DerivedDataCacheTest.h"

#include "Algo/AllOf.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestOwner.h"
#include "TestCacheStore.h"
#include "TestHarness.h"
#include "Tests/ExpectedLogs.h"

#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

namespace UE::DerivedData
{

/**
 * Returns the requests that asked the store whether it holds an entry without writing to it, which are
 * the Replicate visits that FCache starts on a store that does not store them, and the gets from the
 * hierarchy. Only meaningful for a read-only store that is only probed, because this also returns any
 * other Replicate visit or query that the store received.
 */
[[nodiscard]] static TArray<FTestCacheStoreRequest> GetProbeRequests(
	const ITestCacheStore& Store,
	const ECacheStoreRequestType Type = ECacheStoreRequestType::None)
{
	return GetRequests(Store, Type, [](ECacheStoreOp Op) { return Op == ECacheStoreOp::Replicate || Op == ECacheStoreOp::Query; });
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
	const FValueWithId Value0Diff(Id0, CreateTestValue(3));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2}))};

	SECTION("Each store is asked only for the values that earlier stores did not provide")
	{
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
		const TArray<FTestCacheStoreRequest> Requests0 = GetQueryRequests(*Store0);
		REQUIRE(Requests0.Num() == 1);
		CHECK(Requests0[0].Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Requests0[0].Policy.GetValuePolicy(Id0) == ECachePolicy::Local);
		CHECK(Requests0[0].Policy.GetValuePolicies().Num() == 1);

		Store0->ExecuteAsync();

		// Check that every value except Value0 is requested from Store1.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 1);
		CHECK(Store2->GetTotalRequestCount() == 0);
		const TArray<FTestCacheStoreRequest> Requests1 = GetQueryRequests(*Store1);
		REQUIRE(Requests1.Num() == 1);
		CHECK(Requests1[0].Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Requests1[0].Policy.GetValuePolicy(Id0) == ECachePolicy::None);
		CHECK(Requests1[0].Policy.GetValuePolicies().Num() == 1);

		Store1->ExecuteAsync();

		// Check that every value except Value0 and Value1 is requested from Store2.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 1);
		CHECK(Store2->GetTotalRequestCount() == 1);
		const TArray<FTestCacheStoreRequest> Requests2 = GetQueryRequests(*Store2);
		REQUIRE(Requests2.Num() == 1);
		CHECK(Requests2[0].Policy.GetRecordPolicy() == ECachePolicy::Default);
		CHECK(Requests2[0].Policy.GetValuePolicy(Id0) == ECachePolicy::None);
		CHECK(Requests2[0].Policy.GetValuePolicy(Id1) == ECachePolicy::None);
		CHECK(Requests2[0].Policy.GetValuePolicies().Num() == 2);

		Store2->ExecuteAsync();

		// Check that the complete record is put to Store0. The query flags are masked off because the
		// caches differ in whether propagation keeps them.
		CHECK(Store0->GetTotalRequestCount() == 2);
		const TArray<FTestCacheStoreRequest> Puts0 = GetStoreRequests(*Store0);
		REQUIRE(Puts0.Num() == 1);
		CHECK((Puts0[0].Policy.GetRecordPolicy() & ~ECachePolicy::Query) == ECachePolicy::Store);
		CHECK((Puts0[0].Policy.GetValuePolicy(Id0) & ~ECachePolicy::Query) == ECachePolicy::StoreLocal);
		CHECK(Puts0[0].Policy.GetValuePolicies().Num() == 1);
		CHECK(Puts0[0].Values.Num() == 3);
		CHECK(Algo::AllOf(Puts0[0].Values, &FValue::HasData));

		CHECK(!Store0->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));
		CHECK(!Store0->FindContent(Value2.GetRawHash(), Value2.GetRawSize()));
		Store0->ExecuteAsync();
		CHECK(Store0->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));
		CHECK(Store0->FindContent(Value2.GetRawHash(), Value2.GetRawSize()));

		// Check that the complete record is put to Store1.
		CHECK(Store1->GetTotalRequestCount() == 2);
		const TArray<FTestCacheStoreRequest> Puts1 = GetStoreRequests(*Store1);
		REQUIRE(Puts1.Num() == 1);
		CHECK((Puts1[0].Policy.GetRecordPolicy() & ~ECachePolicy::Query) == ECachePolicy::Store);
		CHECK((Puts1[0].Policy.GetValuePolicy(Id0) & ~ECachePolicy::Query) == ECachePolicy::StoreLocal);
		CHECK(Puts1[0].Policy.GetValuePolicies().Num() == 1);
		CHECK(Puts1[0].Values.Num() == 3);
		CHECK(Algo::AllOf(Puts1[0].Values, &FValue::HasData));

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
		const TArray<FTestCacheStoreRequest> Requests1 = GetQueryRequests(*Store1);
		REQUIRE(Requests1.Num() == 1);
		CHECK(Requests1[0].Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Requests1[0].Policy.GetValuePolicy(Id0) == ECachePolicy::None);
		CHECK(Requests1[0].Policy.GetValuePolicy(Id2) == ECachePolicy::None);
		CHECK(Requests1[0].Policy.GetValuePolicies().Num() == 2);
		Store1->ExecuteAsync();

		// Check that only Value0 is requested from Store1.
		CHECK(Store0->GetTotalRequestCount() == 1);
		CHECK(Store1->GetTotalRequestCount() == 2);
		CHECK(Store2->GetTotalRequestCount() == 0);
		const TArray<FTestCacheStoreRequest> Requests1Repeat = GetQueryRequests(*Store1);
		REQUIRE(Requests1Repeat.Num() == 2);
		CHECK(Requests1Repeat[1].Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Requests1Repeat[1].Policy.GetValuePolicy(Id0) == ECachePolicy::Local);
		CHECK(Requests1Repeat[1].Policy.GetValuePolicy(Id1) == ECachePolicy::None);
		CHECK(Requests1Repeat[1].Policy.GetValuePolicy(Id2) == ECachePolicy::None);
		CHECK(Requests1Repeat[1].Policy.GetValuePolicies().Num() == 3);
		Store1->ExecuteAsync();

		// Execute stores to Store0 and Store2.
		Store0->ExecuteAsync();
		Store2->ExecuteAsync();

		// Wait to ensure that the counts checked below are final.
		Owner.Wait();

		// Check that the complete record was put to Store0 and Store2.
		const TArray<FTestCacheStoreRequest> Puts0 = GetStoreRequests(*Store0);
		const TArray<FTestCacheStoreRequest> Puts2 = GetStoreRequests(*Store2);
		REQUIRE(Puts0.Num() == 1);
		REQUIRE(Puts2.Num() == 1);
		CHECK(Algo::AllOf(Puts0[0].Values, &FValue::HasData));
		CHECK(Algo::AllOf(Puts2[0].Values, &FValue::HasData));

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
		const TArray<FTestCacheStoreRequest> Requests1 = GetQueryRequests(*Store1);
		REQUIRE(Requests1.Num() == 1);
		CHECK(Requests1[0].Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(Requests1[0].Policy.GetValuePolicy(Id0) == ECachePolicy::Local);
		CHECK(Requests1[0].Policy.GetValuePolicy(Id2) == ECachePolicy::None);
		CHECK(Requests1[0].Policy.GetValuePolicies().Num() == 2);
		Store1->ExecuteAsync();

		// Execute stores to Store0 and Store2.
		Store0->ExecuteAsync();
		Store2->ExecuteAsync();

		// Wait to ensure that the counts checked below are final.
		Owner.Wait();

		// Check that the complete record was put to Store0 and Store2.
		const TArray<FTestCacheStoreRequest> Puts0 = GetStoreRequests(*Store0);
		const TArray<FTestCacheStoreRequest> Puts2 = GetStoreRequests(*Store2);
		REQUIRE(Puts0.Num() == 1);
		REQUIRE(Puts2.Num() == 1);
		CHECK(Algo::AllOf(Puts0[0].Values, &FValue::HasData));
		CHECK(Algo::AllOf(Puts2[0].Values, &FValue::HasData));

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
		REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(GetStoreRequests(*Store1, ECacheStoreRequestType::Record).Num() == 0);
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
		REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
		REQUIRE(GetStoreRequests(*Store1, ECacheStoreRequestType::Record).Num() == 1);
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

		// The put first asks the read-only store whether it holds the record, and does not write to it.
		CHECK(GetProbeRequests(*ReadOnly, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(ReadOnly->GetTotalRequestCount() == 1);
		CHECK(Writable->GetTotalRequestCount() == 0);

		ReadOnly->ExecuteAsync();
		Owner.Wait();

		// The record was already present in the read-only store, so the put must not reach the writable store.
		CHECK(GetProbeRequests(*ReadOnly, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(ReadOnly->GetTotalRequestCount() == 1);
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

		CHECK(GetProbeRequests(*ReadOnly, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(Writable->GetTotalRequestCount() == 0);

		ReadOnly->ExecuteAsync(); // Miss on the read-only store; the put descends to the writable store.
		Writable->ExecuteAsync();
		Owner.Wait();

		// The record was not present in the read-only store, so the put must reach the writable store.
		CHECK(GetProbeRequests(*ReadOnly, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(ReadOnly->GetTotalRequestCount() == 1);
		REQUIRE(GetStoreRequests(*Writable, ECacheStoreRequestType::Record).Num() == 1);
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

		CHECK(GetProbeRequests(*ReadOnly, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(Writable->GetTotalRequestCount() == 0);

		ReadOnly->ExecuteAsync();
		Owner.Wait();

		// The value was already present in the read-only store, so the put must not reach the writable store.
		CHECK(GetProbeRequests(*ReadOnly, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(ReadOnly->GetTotalRequestCount() == 1);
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
		REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(GetQueryRequests(*Store1, ECacheStoreRequestType::Record).Num() == 1);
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

		REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(GetQueryRequests(*Store1, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(GetQueryRequests(*Store2, ECacheStoreRequestType::Record).Num() == 0);
		REQUIRE(GetStoreRequests(*Store2, ECacheStoreRequestType::Record).Num() == 1);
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
		REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(GetQueryRequests(*Store1, ECacheStoreRequestType::Value).Num() == 1);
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

		REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(GetQueryRequests(*Store1, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(GetQueryRequests(*Store2, ECacheStoreRequestType::Value).Num() == 0);
		REQUIRE(GetStoreRequests(*Store2, ECacheStoreRequestType::Value).Num() == 1);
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
	CHECK(GetQueryRequests(*Store0, ECacheStoreRequestType::Value).Num() == 1);
	CHECK(GetQueryRequests(*Store1, ECacheStoreRequestType::Value).Num() == 1);
	CHECK(GetStoreRequests(*Store0, ECacheStoreRequestType::Value).Num() == 0);
	CHECK(GetStoreRequests(*Store1, ECacheStoreRequestType::Value).Num() == 0);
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
		CHECK(GetQueryRequests(*WriteOnly, ECacheStoreRequestType::Record).Num() == 0);
		CHECK(GetQueryRequests(*Readable, ECacheStoreRequestType::Record).Num() == 1);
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
		REQUIRE(GetStoreRequests(*Writable, ECacheStoreRequestType::Record).Num() == 1);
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

		CHECK(GetStoreRequests(*Local, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(Remote->GetTotalRequestCount() == 0);
		CHECK_FALSE(Local->FindRecord(Key).IsEmpty());
		CHECK(Remote->FindRecord(Key).IsEmpty());

		CHECK(GetRecordStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetRecordStatus(ECachePolicy::Remote) == EStatus::Error);
		CHECK(GetQueryRequests(*Remote, ECacheStoreRequestType::Record).Num() == 1);
	}

	SECTION("A record put restricted to Remote is stored to and read from the remote store only")
	{
		PutRecord(ECachePolicy::Remote);

		CHECK(GetStoreRequests(*Remote, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(Local->GetTotalRequestCount() == 0);
		CHECK_FALSE(Remote->FindRecord(Key).IsEmpty());
		CHECK(Local->FindRecord(Key).IsEmpty());

		CHECK(GetRecordStatus(ECachePolicy::Remote) == EStatus::Ok);
		CHECK(GetRecordStatus(ECachePolicy::Local) == EStatus::Error);
		CHECK(GetQueryRequests(*Local, ECacheStoreRequestType::Record).Num() == 1);
	}

	SECTION("A record put with the default policy is stored to both")
	{
		PutRecord(ECachePolicy::Default);

		CHECK(GetStoreRequests(*Local, ECacheStoreRequestType::Record).Num() == 1);
		CHECK(GetStoreRequests(*Remote, ECacheStoreRequestType::Record).Num() == 1);
		CHECK_FALSE(Local->FindRecord(Key).IsEmpty());
		CHECK_FALSE(Remote->FindRecord(Key).IsEmpty());

		CHECK(GetRecordStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetRecordStatus(ECachePolicy::Remote) == EStatus::Ok);
	}

	SECTION("A value put restricted to Local is stored to and read from the local store only")
	{
		PutValueWithPolicy(ECachePolicy::Local);

		CHECK(GetStoreRequests(*Local, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(Remote->GetTotalRequestCount() == 0);
		CHECK(Local->FindValue(Key).HasData());
		CHECK_FALSE(Remote->FindValue(Key).HasData());

		CHECK(GetValueStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetValueStatus(ECachePolicy::Remote) == EStatus::Error);
		CHECK(GetQueryRequests(*Remote, ECacheStoreRequestType::Value).Num() == 1);
	}

	SECTION("A value put restricted to Remote is stored to and read from the remote store only")
	{
		PutValueWithPolicy(ECachePolicy::Remote);

		CHECK(GetStoreRequests(*Remote, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(Local->GetTotalRequestCount() == 0);
		CHECK(Remote->FindValue(Key).HasData());
		CHECK_FALSE(Local->FindValue(Key).HasData());

		CHECK(GetValueStatus(ECachePolicy::Remote) == EStatus::Ok);
		CHECK(GetValueStatus(ECachePolicy::Local) == EStatus::Error);
		CHECK(GetQueryRequests(*Local, ECacheStoreRequestType::Value).Num() == 1);
	}

	SECTION("A value put with the default policy is stored to both")
	{
		PutValueWithPolicy(ECachePolicy::Default);

		CHECK(GetStoreRequests(*Local, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(GetStoreRequests(*Remote, ECacheStoreRequestType::Value).Num() == 1);
		CHECK(Local->FindValue(Key).HasData());
		CHECK(Remote->FindValue(Key).HasData());

		CHECK(GetValueStatus(ECachePolicy::Local) == EStatus::Ok);
		CHECK(GetValueStatus(ECachePolicy::Remote) == EStatus::Ok);
	}
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
