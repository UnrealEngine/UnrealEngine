// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformMath.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/MemoryOps.h"

namespace UE::Memory
{

//
// Splits an address into a bucket key, a record index inside that bucket's chunk, and an in-page offset that is discarded.
// Book keeping therefore resolves at Granularity, which means only an allocation's base address maps to its own record.
//
struct FPtrToPoolMapping
{
	FPtrToPoolMapping()
		: PtrToPoolPageBitShift(0)
		, HashKeyShift(0)
		, PoolMask(0)
		, MaxHashBuckets(0)
		, AddressSpaceBase(0)
	{
	}

	explicit FPtrToPoolMapping(uint32 InPageSize, uint64 InNumPoolsPerPage, uint64 AddressBase, uint64 AddressLimit)
	{
		Init(InPageSize, InNumPoolsPerPage, AddressBase, AddressLimit);
	}

	void Init(uint32 InPageSize, uint64 InNumPoolsPerPage, uint64 AddressBase, uint64 AddressLimit)
	{
		const uint64 PoolPageToPoolBitShift = FPlatformMath::CeilLogTwo64(InNumPoolsPerPage);

		PtrToPoolPageBitShift = FPlatformMath::CeilLogTwo(InPageSize);
		HashKeyShift = PtrToPoolPageBitShift + PoolPageToPoolBitShift;
		PoolMask = (1ull << PoolPageToPoolBitShift) - 1;
		MaxHashBuckets = FMath::RoundUpToPowerOfTwo64(AddressLimit - AddressBase) >> HashKeyShift;
		AddressSpaceBase = AddressBase;
	}

	inline void GetHashBucketAndPoolIndices(const void* InPtr, uint32& OutBucketIndex, UPTRINT& OutBucketCollision, uint32& OutPoolIndex) const
	{
		check((UPTRINT)InPtr >= AddressSpaceBase);
		const UPTRINT Ptr = (UPTRINT)InPtr - AddressSpaceBase;
		OutBucketCollision = Ptr >> HashKeyShift;
		OutBucketIndex = uint32(OutBucketCollision & (MaxHashBuckets - 1));
		OutPoolIndex = uint32((Ptr >> PtrToPoolPageBitShift) & PoolMask);
	}

	UE_FORCEINLINE_HINT uint64 GetMaxHashBuckets() const
	{
		return MaxHashBuckets;
	}

	// Inverse of GetHashBucketAndPoolIndices
	inline UPTRINT GetAddress(UPTRINT BucketCollision, uint32 PoolIndex) const
	{
		return UPTRINT(AddressSpaceBase) + (BucketCollision << HashKeyShift) + (UPTRINT(PoolIndex) << PtrToPoolPageBitShift);
	}

private:
	/** Shift to apply to a pointer to get the reference from the indirect tables */
	uint64 PtrToPoolPageBitShift;

	/** Shift required to get required hash table key. */
	uint64 HashKeyShift;

	/** Used to mask off the bits that have been used to lookup the indirect table */
	uint64 PoolMask;

	// PageSize dependent constants
	uint64 MaxHashBuckets;

	// Base address for any virtual allocations. Can be non 0 on some platforms
	uint64 AddressSpaceBase;
};

// Metadata allocation function, it must not route back through FMalloc, because the table's owner sits under FMalloc.
using FAllocMetaFn = void* (*)(SIZE_T Size);

//
// TPtrToRecordTable maps an allocation's base address to a caller-defined record.
// It is a two-level scheme: a flat bucket array covers the whole address space, and each bucket owns one lazily created chunk of records.
// Buckets whose keys collide chain through a circular list, so the fixed array stays small.
//
// A record is "not registered" when it is all zero, so TRecord must treat an all-zero state as empty.
//
// The table performs no locking. Its owner must serialise FindOrCreate against Find.
//
template <typename TRecord>
class TPtrToRecordTable
{
public:
	//
	// InGranularity       - address granularity that records resolve at, normally the OS page size. Must be a power of two.
	// InAddressBase\Limit - the address range the owner's allocations can land in.
	// InChunkBytes        - metadata chunk size. InChunkBytes / sizeof(TRecord) must be a power of two.
	//
	void Init(uint32 InGranularity, uint64 InAddressBase, uint64 InAddressLimit, SIZE_T InChunkBytes, FAllocMetaFn InAllocMeta)
	{
		checkf(FMath::IsPowerOfTwo(InGranularity), TEXT("Record granularity must be a power of two"));
		checkf(InAddressLimit > InAddressBase, TEXT("Empty address range"));

		NumRecordsPerChunk = InChunkBytes / sizeof(TRecord);
		checkf(FMath::IsPowerOfTwo(NumRecordsPerChunk), TEXT("Records per chunk must be a power of two, the mapping masks off its low bits"));

		AddressBase = InAddressBase;
		AddressLimit = InAddressLimit;
		ChunkBytes = InChunkBytes;
		AllocMeta = InAllocMeta;

		Mapping.Init(InGranularity, NumRecordsPerChunk, InAddressBase, InAddressLimit);

		// InChunkBytes sizes a chunk of records and nothing else. The bucket array is small, so rounding it to a chunk would waste a chunk.
		// Each bucket covers InGranularity * NumRecordsPerChunk bytes. A smaller range rounds the bucket count down to zero and the bucket mask stops masking.
		const uint64 NumBuckets = Mapping.GetMaxHashBuckets();
		checkf(NumBuckets > 0, TEXT("Address range of %" UINT64_FMT " bytes is smaller than one chunk covers (%" UINT64_FMT " bytes)"), InAddressLimit - InAddressBase, uint64(InGranularity) * NumRecordsPerChunk);
		const SIZE_T BucketBytes = Align(NumBuckets * sizeof(FBucket), 16);
		Buckets = (FBucket*)AllocMeta(BucketBytes);
		verify(Buckets);
		MetaBytes += BucketBytes;

		DefaultConstructItems<FBucket>(Buckets, NumBuckets);
	}

	// Returns the record that Ptr maps to, creating the chunk that holds it on first use. Never returns null.
	TRecord* FindOrCreate(const void* Ptr)
	{
		checkf(Contains(Ptr), TEXT("Address is outside the range this table was initialised with"));

		uint32  BucketIndex;
		UPTRINT BucketKey;
		uint32  RecordIndex;
		Mapping.GetHashBucketAndPoolIndices(Ptr, BucketIndex, BucketKey, RecordIndex);

		FBucket* FirstBucket = &Buckets[BucketIndex];
		FBucket* Bucket = FirstBucket;
		do
		{
			if (!Bucket->Records)
			{
				Bucket->BucketKey = BucketKey;
				Bucket->Records = CreateChunk();
				return &Bucket->Records[RecordIndex];
			}

			if (Bucket->BucketKey == BucketKey)
			{
				return &Bucket->Records[RecordIndex];
			}

			Bucket = Bucket->Next;
		} while (Bucket != FirstBucket);

		// Every bucket on this chain belongs to another region, so extend the chain.
		FBucket* NewBucket = PopFreeBucket();
		if (!NewBucket->Records)
		{
			NewBucket->Records = CreateChunk();
		}
		NewBucket->BucketKey = BucketKey;
		FirstBucket->Link(NewBucket);

		return &NewBucket->Records[RecordIndex];
	}

	// Returns the record that Ptr maps to, or null when no chunk covers it. Safe to call with an address this table never handed out.
	TRecord* Find(const void* Ptr) const
	{
		if (!Contains(Ptr))
		{
			return nullptr;
		}

		uint32  BucketIndex;
		UPTRINT BucketKey;
		uint32  RecordIndex;
		Mapping.GetHashBucketAndPoolIndices(Ptr, BucketIndex, BucketKey, RecordIndex);

		const FBucket* FirstBucket = &Buckets[BucketIndex];
		const FBucket* Bucket = FirstBucket;
		do
		{
			// An unused bucket has a zero key, which would otherwise match the first region of the address space.
			if (Bucket->Records && Bucket->BucketKey == BucketKey)
			{
				return &Bucket->Records[RecordIndex];
			}

			Bucket = Bucket->Next;
		} while (Bucket != FirstBucket);

		return nullptr;
	}

	FORCEINLINE bool Contains(const void* Ptr) const
	{
		return uint64(Ptr) >= AddressBase && uint64(Ptr) < AddressLimit;
	}

	// Upper bound on the bytes one FindOrCreate takes from AllocMeta: a chunk of records and a page of spare buckets, in two allocations.
	// The owner can use it to prepare that memory before it takes the lock that serialises FindOrCreate.
	FORCEINLINE SIZE_T GetMaxMetaDataSizePerCreate() const
	{
		return ChunkBytes + BucketChunkBytes;
	}

	// Bytes of metadata this table has taken from AllocMeta.
	FORCEINLINE uint64 GetMetaDataSize() const
	{
		return MetaBytes;
	}

	// Calls Visitor(const void* Ptr, const TRecord& Record) for every record of every created chunk, empty records included.
	// Visits chunk by chunk, so addresses ascend within a chunk only. The owner must hold the lock that serialises FindOrCreate.
	template <typename FuncType>
	void ForEachRecord(FuncType&& Visitor) const
	{
		const uint64 NumBuckets = Mapping.GetMaxHashBuckets();
		for (uint64 BucketIndex = 0; BucketIndex < NumBuckets; ++BucketIndex)
		{
			const FBucket* FirstBucket = &Buckets[BucketIndex];
			const FBucket* Bucket = FirstBucket;
			do
			{
				if (Bucket->Records)
				{
					for (uint64 RecordIndex = 0; RecordIndex < NumRecordsPerChunk; ++RecordIndex)
					{
						Visitor((const void*)Mapping.GetAddress(Bucket->BucketKey, uint32(RecordIndex)), Bucket->Records[RecordIndex]);
					}
				}
				Bucket = Bucket->Next;
			} while (Bucket != FirstBucket);
		}
	}

#if !UE_BUILD_SHIPPING
	// Checks that every collision chain is doubly linked, and that each bucket on it owns a chunk under a distinct key that hashes to the chain's slot, O(k^2)
	void Validate() const
	{
		const uint64 NumBuckets = Mapping.GetMaxHashBuckets();
		for (uint64 BucketIndex = 0; BucketIndex < NumBuckets; ++BucketIndex)
		{
			const FBucket* FirstBucket = &Buckets[BucketIndex];
			if (!FirstBucket->Records)
			{
				// The chain only grows once its first bucket is in use
				check(FirstBucket->Next == FirstBucket && FirstBucket->Prev == FirstBucket);
				continue;
			}

			const FBucket* Bucket = FirstBucket;
			do
			{
				check(Bucket->Next->Prev == Bucket);
				check(Bucket->Records);
				check((Bucket->BucketKey & (NumBuckets - 1)) == BucketIndex);
				for (const FBucket* Other = Bucket->Next; Other != FirstBucket; Other = Other->Next)
				{
					check(Other->BucketKey != Bucket->BucketKey);
				}
				Bucket = Bucket->Next;
			} while (Bucket != FirstBucket);
		}
	}
#endif	//~!UE_BUILD_SHIPPING

private:
	static constexpr SIZE_T BucketChunkBytes = 4096;

	struct FBucket
	{
		UPTRINT  BucketKey;
		TRecord* Records;
		FBucket* Prev;
		FBucket* Next;

		FBucket()
			: BucketKey(0)
			, Records(nullptr)
			, Prev(this)
			, Next(this)
		{
		}

		void Link(FBucket* After)
		{
			After->Prev = Prev;
			After->Next = this;
			Prev->Next = After;
			this->Prev = After;
		}

		void Unlink()
		{
			Next->Prev = Prev;
			Prev->Next = Next;
			Prev = this;
			Next = this;
		}
	};

	TRecord* CreateChunk()
	{
		TRecord* Records = (TRecord*)AllocMeta(ChunkBytes);
		verify(Records);
		MetaBytes += ChunkBytes;

		DefaultConstructItems<TRecord>(Records, NumRecordsPerChunk);
		return Records;
	}

	// Spare buckets are carved a page at a time into a free chain. This is not sized by ChunkBytes: only a colliding region needs one.
	FBucket* PopFreeBucket()
	{
		if (!BucketFreeList)
		{
			FBucket* Chunk = (FBucket*)AllocMeta(BucketChunkBytes);
			verify(Chunk);
			MetaBytes += BucketChunkBytes;

			const SIZE_T NumNewBuckets = BucketChunkBytes / sizeof(FBucket);
			BucketFreeList = new (Chunk) FBucket();
			for (SIZE_T Index = 1; Index < NumNewBuckets; ++Index)
			{
				BucketFreeList->Link(new (Chunk + Index) FBucket());
			}
		}

		FBucket* Result = BucketFreeList;
		BucketFreeList = (Result->Next != Result) ? Result->Next : nullptr;
		Result->Unlink();

		return Result;
	}

	FPtrToPoolMapping Mapping;

	FBucket* Buckets = nullptr;			// one entry per address region, allocated up front
	FBucket* BucketFreeList = nullptr;	// spares for regions whose keys collide

	uint64 AddressBase = 0;
	uint64 AddressLimit = 0;
	uint64 NumRecordsPerChunk = 0;
	SIZE_T ChunkBytes = 0;
	uint64 MetaBytes = 0;

	FAllocMetaFn AllocMeta = nullptr;
};

} // namespace UE::Memory
