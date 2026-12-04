// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "DerivedDataCache.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataCacheTest.h"
#include "DerivedDataRequestOwner.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TestCacheStore.h"
#include "TestHarness.h"
#include "Tests/ExpectedLogs.h"
#include "Tests/WarnFilterScope.h"

#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

namespace UE::DerivedData
{

[[nodiscard]] static ICacheEx* CreateVerifyTestCache(const FCacheToTest& CacheToTest, ECacheVerifyPolicy Policy = DefaultCacheVerifyPolicy)
{
	FCacheKeyFilter MatchAllFilter = FCacheKeyFilter::Parse(nullptr, nullptr, nullptr, 100.0f);
	ICacheEx* Cache = CacheToTest.Create();
	Cache->Verify(MatchAllFilter, Policy, {});
	return Cache;
}

/** Suppresses the verbose verify log output so the verify tests are not coupled to exact log strings. */
[[nodiscard]] static FWarnFilterScope FilterVerifyLogs()
{
	return FWarnFilterScope([](const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)
	{
		return Category == "LogDerivedDataCache" &&
			(Verbosity == ELogVerbosity::Display || Verbosity == ELogVerbosity::Warning);
	});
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

	// Flush the puts that replicate each hit to the other store so that no work is pending at teardown.
	Store0->ExecuteAsync();
	Store1->ExecuteAsync();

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

	FRequestOwner Owner(EPriority::Normal);
	EStatus Status = EStatus::Ok;
	Cache->Get({{{TEXTVIEW("ReplayVerifyMiss")}, Key, ECachePolicy::Default}}, Owner,
		[&Status](FCacheGetResponse&& Response) { Status = Response.Status; });
	Owner.Wait();

	CHECK(Status == EStatus::Error);

	// The simulated miss is what the caller observes.
	CHECK(Recorded.BatchCount == 1);
	REQUIRE(Recorded.GetRequests.Num() == 1);
	CHECK(Recorded.GetRequests[0].Key == Key);
	CHECK(Recorded.GetRequests[0].Policy.GetRecordPolicy() == ECachePolicy::Default);
	REQUIRE(Recorded.GetResponses.Num() == 1);
	CHECK(Recorded.GetResponses[0].Status == EStatus::Error);
	CHECK(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 0);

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

	CHECK(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 2);
	CHECK(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 0);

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

	ReplayTest::FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<ReplayTest::FMockReplayWriter>(Recorded), ReplayTest::ReplayMatchAllKeyFilter(), FCacheMethodFilter());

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
	REQUIRE(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
	CHECK(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 0);
	CHECK(EnumHasAllFlags(GetQueryRequests(*Store0, ECacheStoreRequestType::Record)[0].Policy.GetRecordPolicy(), ECachePolicy::SkipData));
	CHECK_FALSE(bCompleted);

	Store0->ExecuteAsync();
	Owner.Wait();

	// Matching meta -> no data Get, no Put, and OnComplete fires with Ok.
	CHECK(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
	CHECK(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 0);
	CHECK(bCompleted);
	CHECK(CompletedStatus == EStatus::Ok);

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
	REQUIRE(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
	CHECK(EnumHasAllFlags(GetQueryRequests(*Store0, ECacheStoreRequestType::Record)[0].Policy.GetRecordPolicy(), ECachePolicy::SkipData));

	Store0->ExecuteAsync();

	// After the meta Get completes with a mismatching hash, verify requests the full data.
	REQUIRE(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 2);
	CHECK_FALSE(EnumHasAllFlags(GetQueryRequests(*Store0, ECacheStoreRequestType::Record)[1].Policy.GetRecordPolicy(), ECachePolicy::SkipData));

	{
		EXPECT_LOG(LogDerivedDataCache, Error, TEXT("Verify: Value ce8f15881282a4001982e3a7 has hash f03bf86f79d121cbfd774dec4a65912e99f5f17c in the newly generated data and hash c610e85212d0697cb161d4ba431ba603f273feee in the cache for Test/5c8f09cfd74330a20726faee4f2173ced180e3f5 from 'VerifyMismatch'."), FExpectedLogCount::AtLeastOnce());
		Store0->ExecuteAsync();
	}

	Owner.Wait();

	// Without OverwriteIfDiffers, no Put is forwarded and the response carries the existing record.
	CHECK(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 0);
	CHECK(bCompleted);
	CHECK(CompletedStatus == EStatus::Ok);
	CHECK(ResponseValueHash == ValueOld.GetRawHash());
}

TEST_CASE("DerivedData::Cache::Verify::MismatchWithFix", "[DerivedData]")
{
	EXPECT_LOG(LogDerivedDataCache, Display, TEXT("Verify: Any record or value that differs will be overwritten."), FExpectedLogCount::AtLeastOnce());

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

	ReplayTest::FRecordedReplay Recorded;
	Cache->StartReplay(MakeUnique<ReplayTest::FMockReplayWriter>(Recorded), ReplayTest::ReplayMatchAllKeyFilter(), FCacheMethodFilter());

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
		EXPECT_LOG(LogDerivedDataCache, Display, TEXT("Verify: Writing newly generated data to the cache for Test/f5dc0894ffa579f76a21ab16681eccf6f5395c1c from 'VerifyMismatchFix'."), FExpectedLogCount::AtLeastOnce());
		Store0->ExecuteAsync();
	}

	// After the full data Get reveals the difference, verify forwards an overwriting Put.
	CHECK(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 2);
	REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
	const FTestCacheStoreRequest ForwardedPut = GetStoreRequests(*Store0, ECacheStoreRequestType::Record)[0];
	CHECK_FALSE(EnumHasAnyFlags(ForwardedPut.Policy.GetRecordPolicy(), ECachePolicy::Query));

	Store0->ExecuteAsync();
	Owner.Wait();

	CHECK(bCompleted);
	CHECK(CompletedStatus == EStatus::Ok);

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

TEST_CASE("DerivedData::Cache::Verify::PutOfTestedKeySkipsVerification", "[DerivedData]")
{
	FWarnFilterScope VerifyLogFilter = FilterVerifyLogs();

	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CreateVerifyTestCache(CacheToTest, ECacheVerifyPolicy::OverwriteIfDiffers));

	ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), Cache->GetCacheStoreOwner(),
		ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

	const FValueId Id0 = FValueId::FromName("0");
	const FValueWithId ValueOld(Id0, CreateTestValue(0xD4D4));
	const FValueWithId ValueNew(Id0, CreateTestValue(0xE5E5));
	const FCacheKey Key{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({1, 2, 3}))};
	Store0->AddRecord(Key, {ValueOld});

	{
		INFO("Get of a verified key simulates a miss without querying any store or marking the key as tested");
		FRequestOwner Owner(EPriority::Blocking);
		Cache->Get({{{TEXTVIEW("VerifyGet")}, Key, ECachePolicy::Default, 111}}, Owner, [](FCacheGetResponse&& Response)
		{
			CHECK(Response.UserData == 111);
			CHECK(Response.Status == EStatus::Error);
		});
		Owner.Wait();
		CHECK(Store0->GetTotalRequestCount() == 0);
	}

	{
		INFO("Put of differing data compares against the cache and overwrites it");
		FCacheRecordBuilder Builder(Key);
		Builder.AddValue(ValueNew);
		FRequestOwner Owner(EPriority::Blocking);
		Cache->Put({{{TEXTVIEW("VerifyPut")}, Builder.Build(), ECachePolicy::Default, 222}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 222);
			CHECK(Response.Status == EStatus::Ok);
		});
		Owner.Wait();

		CHECK(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 2);
		REQUIRE(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 1);
		CHECK_FALSE(EnumHasAnyFlags(GetStoreRequests(*Store0, ECacheStoreRequestType::Record)[0].Policy.GetRecordPolicy(), ECachePolicy::Query));
		const TConstArrayView<FValueWithId> StoredValues = Store0->FindRecord(Key);
		REQUIRE(StoredValues.Num() == 1);
		CHECK(StoredValues[0].GetRawHash() == ValueNew.GetRawHash());
	}

	{
		INFO("Put of a key that was already tested forwards without verification");
		FCacheRecordBuilder Builder(Key);
		Builder.AddValue(ValueNew);
		FRequestOwner Owner(EPriority::Blocking);
		Cache->Put({{{TEXTVIEW("VerifyPutAgain")}, Builder.Build(), ECachePolicy::Default, 333}}, Owner, [](FCachePutResponse&& Response)
		{
			CHECK(Response.UserData == 333);
			CHECK(Response.Status == EStatus::Ok);
		});
		Owner.Wait();
		CHECK(GetQueryRequests(*Store0, ECacheStoreRequestType::Record).Num() == 2);
		CHECK(GetStoreRequests(*Store0, ECacheStoreRequestType::Record).Num() == 2);
	}
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
