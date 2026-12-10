// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnDemandPackageLookup.h"

#include "Algo/BinarySearch.h"
#include "IO/IoStoreOnDemandInternals.h"
#include "Math/UnrealMathUtility.h"

namespace UE::IoStore
{

static bool AreLookupTablesValid(const FOnDemandPackageLookup& Lookup, TConstArrayView<FPackageId> PackageIds)
{
	const TConstArrayView<uint32> BucketStart = Lookup.BucketStart;
	const int32 BucketShift = Lookup.BucketShift;
	const int64 NumBuckets = int64(BucketStart.Num()) - 1;
	if (NumBuckets < 2
		|| FMath::IsPowerOfTwo(NumBuckets) == false
		|| BucketShift != 64 - int32(FMath::FloorLog2_64(uint64(NumBuckets)))
		|| Lookup.PackageChunkIndex.Num() != PackageIds.Num()
		|| BucketStart[0] != 0
		|| BucketStart[int32(NumBuckets)] != uint32(PackageIds.Num()))
	{
		return false;
	}

	for (int32 Bucket = 0; Bucket < int32(NumBuckets); ++Bucket)
	{
		const uint32 End = BucketStart[Bucket + 1];
		if (BucketStart[Bucket] > End || End > uint32(PackageIds.Num()))
		{
			return false;
		}
		for (uint32 Index = BucketStart[Bucket]; Index < End; ++Index)
		{
			if (int32(PackageIds[int32(Index)].Value() >> BucketShift) != Bucket)
			{
				return false;
			}
		}
	}
	return true;
}

FOnDemandPackageLookup FOnDemandPackageLookup::FromToc(TConstArrayView<uint32> InBucketStart, TConstArrayView<uint32> InPackageChunkIndex, uint32 BucketBits)
{
	FOnDemandPackageLookup Lookup;
	Lookup.BucketStart = InBucketStart;
	Lookup.PackageChunkIndex = InPackageChunkIndex;
	// Out of range bits keep the invalid shift of 64, which Validate rejects
	if (BucketBits >= 1 && BucketBits <= 32)
	{
		Lookup.BucketShift = 64 - int32(BucketBits);
	}
	return Lookup;
}

bool FOnDemandPackageLookup::Validate(FIoContainerHeaderView Header)
{
	if (HasTables() && AreLookupTablesValid(*this, Header.PackageIds) == false)
	{
		*this = FOnDemandPackageLookup();
		return false;
	}
	return true;
}

int32 FOnDemandPackageLookup::FindPackageIndex(FIoContainerHeaderView Header, FPackageId PackageId) const
{
	const TConstArrayView<FPackageId> PackageIds = Header.PackageIds;
	if (HasTables())
	{
		const int32 Bucket = int32(PackageId.Value() >> BucketShift);
		const int32 End = int32(BucketStart[Bucket + 1]);
		for (int32 Index = int32(BucketStart[Bucket]); Index < End; ++Index)
		{
			if (PackageIds[Index] == PackageId)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}
	const int32 Index = Algo::LowerBound(PackageIds, PackageId);
	return (Index < PackageIds.Num() && PackageIds[Index] == PackageId) ? Index : INDEX_NONE;
}

int32 FOnDemandPackageLookup::FindPackageChunkIndex(int32 PackageIndex, FPackageId PackageId, TConstArrayView<FIoChunkId> SortedChunkIds) const
{
	const FIoChunkId ChunkId = CreatePackageDataChunkId(PackageId);
	// Not covered by the header hash
	if (PackageChunkIndex.IsValidIndex(PackageIndex))
	{
		const int32 ChunkEntryIndex = int32(PackageChunkIndex[PackageIndex]);
		if (SortedChunkIds.IsValidIndex(ChunkEntryIndex) && SortedChunkIds[ChunkEntryIndex] == ChunkId)
		{
			return ChunkEntryIndex;
		}
	}
	const int32 Index = Algo::LowerBound(SortedChunkIds, ChunkId);
	return (Index < SortedChunkIds.Num() && SortedChunkIds[Index] == ChunkId) ? Index : INDEX_NONE;
}

} // namespace UE::IoStore

#if WITH_IOSTORE_ONDEMAND_TESTS

#include "IO/Serialization/OnDemandContainerToc.h"
#include "Serialization/LargeMemoryWriter.h"
#include "TestHarness.h"

TEST_CASE("IoStore::OnDemand::PackageLookup", "[IoStoreOnDemand]")
{
	using namespace UE::IoStore;

	TArray<FPackageId> PackageIds;
	for (uint64 Index = 1; Index <= 1000; ++Index)
	{
		PackageIds.Add(FPackageId::FromValue(Index * 0x9E3779B97F4A7C15ull));
	}
	PackageIds.Sort();

	FIoContainerHeader SourceHeader;
	SourceHeader.ContainerId = FIoContainerId::FromName(FName(TEXT("PackageLookupTest")));
	SourceHeader.PackageIds = PackageIds;
	SourceHeader.StoreEntries.SetNumZeroed(PackageIds.Num() * int32(sizeof(FFilePackageStoreEntry)));
	FLargeMemoryWriter HeaderAr(0, true);
	HeaderAr << SourceHeader;
	const FIoBuffer RawHeader(FIoBuffer::Clone, HeaderAr.GetData(), uint64(HeaderAr.TotalSize()));

	// The header chunk makes package chunk indices differ from package indices
	TArray<FIoChunkId> ChunkIds;
	ChunkIds.Add(CreateContainerHeaderChunkId(SourceHeader.ContainerId));
	for (const FPackageId& PackageId : PackageIds)
	{
		ChunkIds.Add(CreatePackageDataChunkId(PackageId));
	}
	ChunkIds.Sort();

	const uint32 BucketBits = Serialization::V2::GetPackageLookupBucketBits(uint32(PackageIds.Num()));
	TArray<uint32> BucketStart;
	TArray<uint32> PackageChunkIndex;
	for (uint32 Bucket = 0, PackageIndex = 0; Bucket <= (1u << BucketBits); ++Bucket)
	{
		while (PackageIndex < uint32(PackageIds.Num()) && (PackageIds[int32(PackageIndex)].Value() >> (64 - BucketBits)) < Bucket)
		{
			++PackageIndex;
		}
		BucketStart.Add(PackageIndex);
	}
	for (const FPackageId& PackageId : PackageIds)
	{
		PackageChunkIndex.Add(uint32(Algo::BinarySearch(ChunkIds, CreatePackageDataChunkId(PackageId))));
	}

	FIoContainerHeaderView HeaderView;
	FIoContainerHeaderStorage HeaderStorage;
	REQUIRE(FIoContainerHeaderView::Read(RawHeader, EIoContainerHeaderReadOptions::None, HeaderView, HeaderStorage).IsOk());

	auto CheckLookups = [&PackageIds, &ChunkIds, &HeaderView](const FOnDemandPackageLookup& Lookup)
	{
		for (int32 Index = 0; Index < PackageIds.Num(); ++Index)
		{
			CHECK(Lookup.FindPackageIndex(HeaderView, PackageIds[Index]) == Index);
			const int32 ChunkIndex = Lookup.FindPackageChunkIndex(Index, PackageIds[Index], ChunkIds);
			REQUIRE(ChunkIds.IsValidIndex(ChunkIndex));
			CHECK(ChunkIds[ChunkIndex] == CreatePackageDataChunkId(PackageIds[Index]));
		}
		for (uint64 Value = 1; Value <= 1000; ++Value)
		{
			CHECK(Lookup.FindPackageIndex(HeaderView, FPackageId::FromValue(Value * 0x9E3779B97F4A7C15ull + 1)) == INDEX_NONE);
		}
	};

	SECTION("lookups through valid tables match the sorted PackageIds")
	{
		FOnDemandPackageLookup Lookup = FOnDemandPackageLookup::FromToc(BucketStart, PackageChunkIndex, BucketBits);
		CHECK(Lookup.Validate(HeaderView));
		CHECK(Lookup.HasTables());
		CheckLookups(Lookup);
	}

	SECTION("tables that do not match the header are dropped")
	{
		TArray<uint32> BadBucketStart = BucketStart;
		BadBucketStart[1] += 1;
		FOnDemandPackageLookup Lookup = FOnDemandPackageLookup::FromToc(BadBucketStart, PackageChunkIndex, BucketBits);
		CHECK(Lookup.Validate(HeaderView) == false);
		CHECK(Lookup.HasTables() == false);
		CheckLookups(Lookup);

		Lookup = FOnDemandPackageLookup::FromToc(BucketStart, PackageChunkIndex, BucketBits + 1);
		CHECK(Lookup.Validate(HeaderView) == false);
		CHECK(Lookup.HasTables() == false);
		CheckLookups(Lookup);

		Lookup = FOnDemandPackageLookup::FromToc(BucketStart, PackageChunkIndex, 0x80000000u);
		CHECK(Lookup.Validate(HeaderView) == false);
		CHECK(Lookup.HasTables() == false);
		CheckLookups(Lookup);
	}

	SECTION("a wrong chunk index falls back to searching the chunk ids")
	{
		TArray<uint32> BadPackageChunkIndex = PackageChunkIndex;
		BadPackageChunkIndex[0] = BadPackageChunkIndex[1];
		BadPackageChunkIndex[2] = MAX_uint32;
		FOnDemandPackageLookup Lookup = FOnDemandPackageLookup::FromToc(BucketStart, BadPackageChunkIndex, BucketBits);
		CHECK(Lookup.Validate(HeaderView));
		CHECK(Lookup.HasTables());
		CheckLookups(Lookup);
	}

	SECTION("without tables lookups search the sorted PackageIds")
	{
		FOnDemandPackageLookup Lookup = FOnDemandPackageLookup::FromToc({}, {}, 0);
		CHECK(Lookup.Validate(HeaderView));
		CHECK(Lookup.HasTables() == false);
		CheckLookups(Lookup);
	}
}

#endif
