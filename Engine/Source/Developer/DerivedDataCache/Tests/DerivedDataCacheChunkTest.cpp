// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "DerivedDataCache.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataCacheTest.h"
#include "DerivedDataRequestOwner.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TestCacheStore.h"
#include "TestHarness.h"

#include <atomic>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

namespace UE::DerivedData
{

TEST_CASE("DerivedData::Cache::Chunks", "[DerivedData]")
{
	const FCacheToTest CacheToTest = GENERATE(from_range(GCachesToTest, GCachesToTest + UE_ARRAY_COUNT(GCachesToTest)));
	CAPTURE(CacheToTest.Name);
	TUniquePtr<ICacheEx> Cache(CacheToTest.Create());
	ICacheStoreOwner& StoreOwner = Cache->GetCacheStoreOwner();

	const FValueId Id0 = FValueId::FromName("0");
	const FValueId Id1 = FValueId::FromName("1");
	const FCacheKey KeyA{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({30, 31, 32}))};
	const FCacheKey KeyB{FCacheBucket("Test"), FIoHash::HashBuffer(MakeMemoryView<uint8>({33, 34, 35}))};
	const FSharedString Name(TEXTVIEW("Chunks"));

	SECTION("Chunks of one record become one record request and replicate")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValueWithId Value0(Id0, CreateIndexValue(0, 1024));
		const FValueWithId Value1(Id1, CreateIndexValue(0, 16));
		Store1->AddRecord(KeyA, {Value0, Value1});

		FRequestOwner Owner(EPriority::Blocking);
		std::atomic<uint32> OkCount = 0;
		Cache->GetChunks(
			{
				{Name, KeyA, Id0, 512 * sizeof(uint32), 256 * sizeof(uint32), {}, ECachePolicy::Default, 0},
				{Name, KeyA, Id0, 0, 16 * sizeof(uint32), {}, ECachePolicy::Default, 1},
				{Name, KeyA, Id1, 0, 16 * sizeof(uint32), {}, ECachePolicy::Default, 2},
			},
			Owner,
			[&OkCount](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				const uint64 ExpectedOffset = Response.UserData == 0 ? 512 * sizeof(uint32) : 0;
				CHECK(Response.RawOffset == ExpectedOffset);
				CHECK(Response.RawData.GetSize() == Response.RawSize);
				CHECK(IsIndexData(Response.RawData, uint32(ExpectedOffset / sizeof(uint32))));
				OkCount.fetch_add(1, std::memory_order_relaxed);
			});
		Owner.Wait();
		CHECK(OkCount == 3);
	}

	SECTION("Chunks of a value entry become one value request and replicate")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		Store1->AddValue(KeyA, CreateIndexValue(0, 1024));

		FRequestOwner Owner(EPriority::Blocking);
		Cache->GetChunks({{Name, KeyA, {}, 256 * sizeof(uint32), 128 * sizeof(uint32), {}, ECachePolicy::Default, 7}}, Owner,
			[](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				CHECK(Response.UserData == 7);
				CHECK(Response.RawSize == 128 * sizeof(uint32));
				CHECK(Response.RawData.GetSize() == Response.RawSize);
				CHECK(IsIndexData(Response.RawData, 256));
			});
		Owner.Wait();
	}

	SECTION("Chunks of two keys become one request for each key")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValueWithId ValueA(Id0, CreateIndexValue(0, 1024));
		const FValueWithId ValueB(Id0, CreateIndexValue(0, 512));
		Store1->AddRecord(KeyA, {ValueA});
		Store1->AddRecord(KeyB, {ValueB});

		FRequestOwner Owner(EPriority::Blocking);
		std::atomic<uint32> OkCount = 0;
		Cache->GetChunks(
			{
				{Name, KeyA, Id0, 0, 16 * sizeof(uint32), {}, ECachePolicy::Default, 0},
				{Name, KeyB, Id0, 0, 16 * sizeof(uint32), {}, ECachePolicy::Default, 1},
				{Name, KeyA, Id0, 64 * sizeof(uint32), 16 * sizeof(uint32), {}, ECachePolicy::Default, 2},
				{Name, KeyB, Id0, 64 * sizeof(uint32), 16 * sizeof(uint32), {}, ECachePolicy::Default, 3},
			},
			Owner,
			[&OkCount](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				CHECK(Response.RawSize == 16 * sizeof(uint32));
				CHECK(Response.RawData.GetSize() == Response.RawSize);
				OkCount.fetch_add(1, std::memory_order_relaxed);
			});
		Owner.Wait();
		CHECK(OkCount == 4);
	}

	SECTION("A record chunk and a value chunk for one key become separate requests")
	{
		ITestCacheStore* Store = CreateTestCacheStore(TEXT("Store"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValueWithId RecordValue(Id0, CreateIndexValue(0, 1024));
		const FValue EntryValue = CreateIndexValue(4096, 512);
		Store->AddRecord(KeyA, {RecordValue});
		Store->AddValue(KeyA, EntryValue);

		FRequestOwner Owner(EPriority::Blocking);
		std::atomic<uint32> OkCount = 0;
		Cache->GetChunks(
			{
				{Name, KeyA, Id0, 0, MAX_uint64, {}, ECachePolicy::Default, 0},
				{Name, KeyA, {}, 0, MAX_uint64, {}, ECachePolicy::Default, 1},
			},
			Owner,
			[&OkCount, &RecordValue, &EntryValue](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				const FValue& Expected = Response.Id.IsValid() ? static_cast<const FValue&>(RecordValue) : EntryValue;
				CHECK(Response.RawHash == Expected.GetRawHash());
				CHECK(Response.RawSize == Expected.GetRawSize());
				CHECK(Response.RawData.GetSize() == Response.RawSize);
				OkCount.fetch_add(1, std::memory_order_relaxed);
			});
		Owner.Wait();
		CHECK(OkCount == 2);
	}

	SECTION("Chunks of one key with different locations become separate requests")
	{
		ITestCacheStore* Local = CreateTestCacheStore(TEXT("Local"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Remote = CreateTestCacheStore(TEXT("Remote"), StoreOwner,
			ECacheStoreFlags::Remote | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValueWithId Value0(Id0, CreateIndexValue(0, 1024));
		const FValueWithId Value1(Id1, CreateIndexValue(0, 1024));
		Remote->AddRecord(KeyA, {Value0, Value1});

		FRequestOwner Owner(EPriority::Blocking);
		EStatus LocalOnlyStatus = EStatus::Ok;
		EStatus DefaultStatus = EStatus::Error;
		Cache->GetChunks(
			{
				{Name, KeyA, Id0, 0, 16 * sizeof(uint32), {}, ECachePolicy::QueryLocal, 0},
				{Name, KeyA, Id1, 0, 16 * sizeof(uint32), {}, ECachePolicy::Default, 1},
			},
			Owner,
			[&LocalOnlyStatus, &DefaultStatus](FCacheGetChunkResponse&& Response)
			{
				(Response.UserData == 0 ? LocalOnlyStatus : DefaultStatus) = Response.Status;
			});
		Owner.Wait();

		// The chunk that may query only local stores is not routed to the remote store that holds it.
		CHECK(LocalOnlyStatus == EStatus::Error);
		CHECK(DefaultStatus == EStatus::Ok);
	}

	SECTION("A chunk request for a whole value replicates it to a later local store")
	{
		ITestCacheStore* Local0 = CreateTestCacheStore(TEXT("Local0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Local1 = CreateTestCacheStore(TEXT("Local1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValue EntryValue = CreateIndexValue(0, 1024);
		Local0->AddValue(KeyA, EntryValue);

		FRequestOwner Owner(EPriority::Blocking);
		Cache->GetChunks({{Name, KeyA, {}, 0, MAX_uint64, {}, ECachePolicy::Default, 15}}, Owner,
			[&EntryValue](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				CHECK(Response.RawOffset == 0);
				CHECK(Response.RawSize == EntryValue.GetRawSize());
				CHECK(Response.RawHash == EntryValue.GetRawHash());
				CHECK(Response.RawData.GetSize() == Response.RawSize);
			});
		Owner.Wait();
	}

	SECTION("Chunk requests that skip the data are answered from the values of a separate request")
	{
		ITestCacheStore* Store = CreateTestCacheStore(TEXT("Store"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValueWithId Value0(Id0, CreateIndexValue(0, 1024));
		const FValueWithId Value1(Id1, CreateIndexValue(2048, 512));
		Store->AddRecord(KeyA, {Value0, Value1});

		FRequestOwner Owner(EPriority::Blocking);
		std::atomic<uint32> OkCount = 0;
		Cache->GetChunks(
			{
				{Name, KeyA, Id0, 8 * sizeof(uint32), 16 * sizeof(uint32), {}, ECachePolicy::Default, 0},
				{Name, KeyA, Id0, 8 * sizeof(uint32), 16 * sizeof(uint32), {}, ECachePolicy::Default | ECachePolicy::SkipData, 1},
				{Name, KeyA, Id1, 0, MAX_uint64, {}, ECachePolicy::Default | ECachePolicy::SkipData, 2},
			},
			Owner,
			[&OkCount, &Id0, &Value0, &Value1](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				const FValue& Expected = Response.Id == Id0 ? static_cast<const FValue&>(Value0) : Value1;
				CHECK(Response.RawHash == Expected.GetRawHash());
				if (Response.UserData == 0)
				{
					CHECK(Response.RawSize == 16 * sizeof(uint32));
					CHECK(Response.RawData.GetSize() == Response.RawSize);
				}
				else
				{
					// A chunk request that skips the data receives the size of the sub-range and the
					// raw hash of the value that contains it, and no data.
					CHECK(Response.RawSize == (Response.UserData == 1 ? 16 * sizeof(uint32) : Expected.GetRawSize()));
					CHECK(Response.RawData.IsNull());
				}
				OkCount.fetch_add(1, std::memory_order_relaxed);
			});
		Owner.Wait();
		CHECK(OkCount == 3);
	}

	SECTION("Chunks of values held by different stores are satisfied across the traversal")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValueWithId Value0(Id0, CreateIndexValue(0, 1024));
		const FValueWithId Value1(Id1, CreateIndexValue(2048, 1024));
		Store0->AddRecord(KeyA, {Value0});
		Store1->AddRecord(KeyA, {Value0, Value1});

		FRequestOwner Owner(EPriority::Blocking);
		std::atomic<uint32> OkCount = 0;
		Cache->GetChunks(
			{
				{Name, KeyA, Id0, 0, 8 * sizeof(uint32), {}, ECachePolicy::Default, 0},
				{Name, KeyA, Id1, 0, 8 * sizeof(uint32), {}, ECachePolicy::Default, 1},
			},
			Owner,
			[&OkCount, &Value0, &Value1](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				CHECK(Response.RawSize == 8 * sizeof(uint32));
				CHECK(Response.RawData.GetSize() == Response.RawSize);
				const FValue& Expected = Response.UserData == 0 ? static_cast<const FValue&>(Value0) : Value1;
				CHECK(Response.RawHash == Expected.GetRawHash());
				CHECK(IsIndexData(Response.RawData, Response.UserData == 0 ? 0 : 2048));
				OkCount.fetch_add(1, std::memory_order_relaxed);
			});
		Owner.Wait();
		CHECK(OkCount == 2);
	}

	SECTION("A partial record merges across stores and propagates with its metadata")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store2 = CreateTestCacheStore(TEXT("Store2"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FCbObject Meta = [] { FCbWriter Writer; Writer.BeginObject(); Writer << "Name" << 1; Writer.EndObject(); return Writer.Save().AsObject(); }();
		const FValueWithId Value0(Id0, CreateIndexValue(0, 1024));
		const FValueWithId Value1(Id1, CreateIndexValue(2048, 1024));
		// Store1 holds the record and the metadata, but only has the data for one of its values.
		Store1->AddRecord(KeyA, {Value0, Value1.RemoveData()}, &Meta);
		Store2->AddRecord(KeyA, {Value0, Value1}, &Meta);

		FRequestOwner Owner(EPriority::Blocking);
		std::atomic<uint32> OkCount = 0;
		Cache->GetChunks(
			{
				{Name, KeyA, Id0, 0, 8 * sizeof(uint32), {}, ECachePolicy::Default, 0},
				{Name, KeyA, Id1, 0, 8 * sizeof(uint32), {}, ECachePolicy::Default, 1},
			},
			Owner,
			[&OkCount, &Value0, &Value1](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.Status == EStatus::Ok);
				const FValue& Expected = Response.UserData == 0 ? static_cast<const FValue&>(Value0) : Value1;
				CHECK(Response.RawHash == Expected.GetRawHash());
				CHECK(Response.RawData.GetSize() == 8 * sizeof(uint32));
				OkCount.fetch_add(1, std::memory_order_relaxed);
			});
		Owner.Wait();
		CHECK(OkCount == 2);
	}

	SECTION("A chunk with an unexpected raw hash is not satisfied and is not replicated")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		Store1->AddRecord(KeyA, {FValueWithId(Id0, CreateIndexValue(0, 1024))});
		const FIoHash DifferentHash = FIoHash::HashBuffer(MakeMemoryView<uint8>({36, 37, 38}));

		FRequestOwner Owner(EPriority::Blocking);
		Cache->GetChunks({{Name, KeyA, Id0, 0, MAX_uint64, DifferentHash, ECachePolicy::Default, 9}}, Owner,
			[](FCacheGetChunkResponse&& Response)
			{
				CHECK(Response.UserData == 9);
				CHECK(Response.Status == EStatus::Error);
				CHECK(Response.RawSize == 0);
				CHECK(Response.RawHash.IsZero());
				CHECK(Response.RawData.IsNull());
			});
		Owner.Wait();
	}

	SECTION("A chunk past the end of a value is satisfied with an empty buffer")
	{
		ITestCacheStore* Store0 = CreateTestCacheStore(TEXT("Store0"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);
		ITestCacheStore* Store1 = CreateTestCacheStore(TEXT("Store1"), StoreOwner,
			ECacheStoreFlags::Local | ECacheStoreFlags::Query | ECacheStoreFlags::Store, ETestCacheStoreFlags::None);

		const FValue EntryValue = CreateIndexValue(0, 1024);
		Store1->AddValue(KeyA, EntryValue);

		FRequestOwner Owner(EPriority::Blocking);
		Cache->GetChunks({{Name, KeyA, {}, 1024 * 1024 * 1024, 512, {}, ECachePolicy::Default, 11}}, Owner,
			[&EntryValue](FCacheGetChunkResponse&& Response)
			{
				// The sub-range is clamped to the value, which is why an out of bounds offset is a hit
				// with no bytes rather than an error.
				CHECK(Response.UserData == 11);
				CHECK(Response.Status == EStatus::Ok);
				CHECK(Response.RawOffset == 1024 * 1024 * 1024);
				CHECK(Response.RawSize == 0);
				CHECK(Response.RawHash == EntryValue.GetRawHash());
				CHECK(Response.RawData);
				CHECK(Response.RawData.GetSize() == 0);
			});
		Owner.Wait();
	}
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
