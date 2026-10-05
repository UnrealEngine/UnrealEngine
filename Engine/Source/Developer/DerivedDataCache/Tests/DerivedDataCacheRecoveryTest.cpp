// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Algo/AllOf.h"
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

TEST_CASE("DerivedData::Cache::RecoverValueData", "[DerivedData]")
{
	// Value data that no store holds under the key of the record is completed from content that a later
	// store holds under another key. FCache recovers it with RecoverOrQuery and the hierarchy queries for
	// the missing value, which reach the stores as the same requests.
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
	ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueId Id1 = FValueId::FromName("1");
	const FValueWithId Value0(Id0, CreateTestValue(0x50));
	const FValueWithId Value1(Id1, CreateTestValue(0x51));
	const FCacheKey KeyA{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({60, 61, 62}))};
	const FCacheKey KeyB{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({63, 64, 65}))};

	// Store1 can serve the data of Value1 because the record under KeyB wrote content with the same raw
	// hash, and content is addressed by hash.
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

	// The partial record from Store0 is requested with PartialRecord so that the value it is missing can
	// be recovered instead of discarding everything that it did hold.
	const TArray<FTestCacheStoreRequest> Queries0 = GetQueryRequests(*Store0, ECacheStoreRequestType::Record);
	REQUIRE(Queries0.Num() == 1);
	CHECK(EnumHasAnyFlags(Queries0[0].Policy.GetRecordPolicy(), ECachePolicy::PartialRecord));

	// Store1 is visited once, for the missing value alone: the value that Store0 supplied is dropped
	// from the policy rather than being transferred a second time.
	const TArray<FTestCacheStoreRequest> Queries1 = GetQueryRequests(*Store1, ECacheStoreRequestType::Record);
	REQUIRE(Queries1.Num() == 1);
	const FCacheRecordPolicy& Store1Policy = Queries1[0].Policy;
	CHECK(Store1Policy.GetValuePolicy(Id0) == ECachePolicy::None);
	CHECK(EnumHasAnyFlags(Store1Policy.GetValuePolicy(Id1), ECachePolicy::Query));
	CHECK(!EnumHasAnyFlags(Store1Policy.GetValuePolicy(Id1), ECachePolicy::SkipData));

	// The recovered data completes the record on the store that was missing it.
	CHECK(Store0->FindContent(Value1.GetRawHash(), Value1.GetRawSize()));
	CHECK(Algo::AllOf(Store0->FindRecord(KeyA), &FValue::HasData));
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
