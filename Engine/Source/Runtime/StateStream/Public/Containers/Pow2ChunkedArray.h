// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "Templates/UnrealTemplate.h" // MoveTemp / Forward (required for standalone header compilation)
#include <atomic>

namespace UE::StateStream::Private
{

/** Array of chunks, each twice the size of the previous. Add and access are O(1), and Add is thread-safe.
 *  It never reallocates, so references stay valid. */
template<typename T, uint32 MinSize = 16, uint32 MaxSize = 16777216>
class FPow2ChunkedArray
{
public:
	enum : uint32 { SkipCount = FGenericPlatformMath::CeilLogTwo(MinSize) };
	enum : uint32 { BucketCount = FGenericPlatformMath::CeilLogTwo(MaxSize) - SkipCount + 1 };

	// GetBucketIndex / GetBucketStart assume 16-element first bucket
	static_assert(MinSize == 16, "FPow2ChunkedArray bucket index math only supports MinSize == 16");

	inline FPow2ChunkedArray();
	inline ~FPow2ChunkedArray();

	/** Deep copy - element-wise (nested containers copy recursively). NOT thread-safe: the source must
	 *  not be concurrently grown and the destination must not be concurrently accessed. */
	inline FPow2ChunkedArray(const FPow2ChunkedArray& Other);
	inline FPow2ChunkedArray& operator=(const FPow2ChunkedArray& Other);

	/** Move - steals the buckets and empties the source (its destructor becomes a no-op). NOT thread-safe. */
	inline FPow2ChunkedArray(FPow2ChunkedArray&& Other);
	inline FPow2ChunkedArray& operator=(FPow2ChunkedArray&& Other);

	inline T& Add(const T& Value, uint32& OutIndex);
	inline T& Add(const T& Value);
	inline T& Add(T&& Value);

	/** Append a default-constructed element (grow-to-cover helper) */
	inline T& AddDefaulted();

	/** Bulk grow to NewNum slots WITHOUT constructing elements - single-threaded (caller serializes);
	 *  the caller owns element lifetime in the grown range. No-op when NewNum <= Num(). */
	inline void GrowToNum(uint32 NewNum);

	/** Bulk grow that COPY-CONSTRUCTS every new slot from InitValue BEFORE publishing Size - the
	 *  grow primitive for a lock-SERIALIZED grower racing lock-free probes (IsValidIndex / GetPtr /
	 *  GetOr): a probe either fails on the old Size or sees fully constructed elements. Add /
	 *  AddUninitialized do NOT give this guarantee - their concurrent-adder contract claims Size
	 *  first and writes the element after, so a racing prober can pass the bounds check and read an
	 *  unconstructed slot. Single-threaded with respect to other growers. No-op when NewNum <= Num(). */
	inline void GrowToNumConstructed(uint32 NewNum, const T& InitValue);

	inline const T& operator[](uint32 Index) const;
	inline T& operator[](uint32 Index);

	inline uint32 Num() const;
	inline bool IsValidIndex(uint32 Index) const { return Index < Size; }

	inline const T& GetElementAt(uint32 Index) const;

	/** Lock-free tolerant element access: returns nullptr when Index is out of range OR when the
	 *  element's bucket is not yet published by a concurrent Add (Size is incremented before the
	 *  bucket CAS, so a racing reader can observe the count without the bucket). */
	inline const T* GetPtr(uint32 Index) const;
	inline T* GetPtr(uint32 Index) { return const_cast<T*>(static_cast<const FPow2ChunkedArray*>(this)->GetPtr(Index)); }

	/** Lock-free tolerant read by value: Default when out of range or bucket unpublished. */
	inline T GetOr(uint32 Index, const T& Default) const
	{
		const T* Ptr = GetPtr(Index);
		return Ptr ? *Ptr : Default;
	}

	inline void* AddUninitialized(uint32& OutIndex);

	inline uint32 GetBucketIndex(uint32 Index) const;
	inline uint32 GetBucketStart(uint32 BucketIndex) const;
	inline uint32 GetBucketSize(uint32 BucketIndex) const;
	inline void Reset();

private:
	/** In-place deep copy: REUSES already-allocated buckets (mallocs only missing ones, never frees
	 *  surplus capacity) and copy-assigns over live elements - so repeated copies into the same target
	 *  (e.g. the per-tick accessor copy-forward) are allocation-free in steady state. Also correct on an
	 *  empty target (the copy-ctor path). Single-threaded (the target must not be concurrently accessed). */
	inline void CopyFrom(const FPow2ChunkedArray& Other);

	/** Raw slot address without the liveness check (for constructing into not-yet-published slots) */
	inline T* GetSlotPtr(uint32 Index)
	{
		const uint32 BucketIndex = GetBucketIndex(Index);
		return reinterpret_cast<T*>(Buckets[BucketIndex]) + (Index - GetBucketStart(BucketIndex));
	}

	std::atomic<uint32> Size;
	volatile int64 Buckets[BucketCount];
};

template<typename T, uint32 MinSize, uint32 MaxSize>
void FPow2ChunkedArray<T, MinSize, MaxSize>::Reset()
{
	// Visit every bucket, not only those covering Size: CopyFrom keeps surplus buckets when it shrinks
	uint32 Left = Size;
	for (uint32 BucketIndex=0; BucketIndex < BucketCount; ++BucketIndex)
	{
		T* Elements = reinterpret_cast<T*>(Buckets[BucketIndex]);
		uint32 LeftInBucket = FPlatformMath::Min(Left, GetBucketSize(BucketIndex));
		if (!std::is_trivially_destructible_v<T>)
		{
			for (uint32 I=0, E=LeftInBucket; I!=E; ++I)
			{
				Elements[I].~T();
			}
		}
		Left -= LeftInBucket;
		FMemory::Free(Elements);
	}
	// Return to a valid empty state (required by move-assign, which Resets then steals the buckets)
	Size = 0;
	FMemory::Memset((int64*)Buckets, 0, sizeof(Buckets));
}

template<typename T, uint32 MinSize, uint32 MaxSize>
void FPow2ChunkedArray<T, MinSize, MaxSize>::CopyFrom(const FPow2ChunkedArray<T, MinSize, MaxSize>& Other)
{
	const uint32 OldNum = Size;
	const uint32 NewNum = Other.Size;

	// Ensure buckets cover the target range (reuse existing ones)
	for (uint32 BucketIndex = 0, LastBucket = NewNum ? GetBucketIndex(NewNum - 1) : 0; NewNum && BucketIndex <= LastBucket; ++BucketIndex)
	{
		if (!Buckets[BucketIndex])
		{
			Buckets[BucketIndex] = int64(FMemory::Malloc(GetBucketSize(BucketIndex) * sizeof(T), alignof(T)));
		}
	}

	if constexpr (std::is_trivially_copyable_v<T>)
	{
		// Bucket-wise memcpy of the covered range (no element lifetimes to manage)
		uint32 Left = NewNum;
		for (uint32 BucketIndex = 0; Left; ++BucketIndex)
		{
			const uint32 CountInBucket = FPlatformMath::Min(Left, GetBucketSize(BucketIndex));
			FMemory::Memcpy(reinterpret_cast<T*>(Buckets[BucketIndex]),
				reinterpret_cast<const T*>(Other.Buckets[BucketIndex]), CountInBucket * sizeof(T));
			Left -= CountInBucket;
		}
	}
	else
	{
		// Copy-assign over live elements (they reuse their own allocations), construct into fresh
		// slots, destruct any surplus when shrinking.
		const uint32 OverlapNum = FPlatformMath::Min(OldNum, NewNum);
		for (uint32 I = 0; I < OverlapNum; ++I)
		{
			(*this)[I] = Other[I];
		}
		for (uint32 I = OldNum; I < NewNum; ++I)
		{
			new (GetSlotPtr(I)) T(Other[I]);
		}
		for (uint32 I = NewNum; I < OldNum; ++I)
		{
			(*this)[I].~T();
		}
	}
	Size = NewNum;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
FPow2ChunkedArray<T, MinSize, MaxSize>::FPow2ChunkedArray(const FPow2ChunkedArray<T, MinSize, MaxSize>& Other)
{
	Size = 0;
	FMemory::Memset((int64*)Buckets, 0, sizeof(Buckets));
	CopyFrom(Other);
}

template<typename T, uint32 MinSize, uint32 MaxSize>
FPow2ChunkedArray<T, MinSize, MaxSize>& FPow2ChunkedArray<T, MinSize, MaxSize>::operator=(const FPow2ChunkedArray<T, MinSize, MaxSize>& Other)
{
	if (this != &Other)
	{
		// In-place: reuses this container's buckets and its elements' allocations (see CopyFrom).
		CopyFrom(Other);
	}
	return *this;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
FPow2ChunkedArray<T, MinSize, MaxSize>::FPow2ChunkedArray(FPow2ChunkedArray<T, MinSize, MaxSize>&& Other)
{
	Size = Other.Size.load();
	FMemory::Memcpy((void*)Buckets, (const void*)Other.Buckets, sizeof(Buckets));
	// Empty the source so its destructor is a no-op (the critical double-free guard)
	Other.Size = 0;
	FMemory::Memset((int64*)Other.Buckets, 0, sizeof(Other.Buckets));
}

template<typename T, uint32 MinSize, uint32 MaxSize>
FPow2ChunkedArray<T, MinSize, MaxSize>& FPow2ChunkedArray<T, MinSize, MaxSize>::operator=(FPow2ChunkedArray<T, MinSize, MaxSize>&& Other)
{
	if (this != &Other)
	{
		Reset();
		Size = Other.Size.load();
		FMemory::Memcpy((void*)Buckets, (const void*)Other.Buckets, sizeof(Buckets));
		Other.Size = 0;
		FMemory::Memset((int64*)Other.Buckets, 0, sizeof(Other.Buckets));
	}
	return *this;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
FPow2ChunkedArray<T, MinSize, MaxSize>::FPow2ChunkedArray()
{
	FMemory::Memset((int64*)Buckets, 0, sizeof(Buckets));
}

template<typename T, uint32 MinSize, uint32 MaxSize>
FPow2ChunkedArray<T, MinSize, MaxSize>::~FPow2ChunkedArray()
{
	Reset();
}

template<typename T, uint32 MinSize, uint32 MaxSize>
T& FPow2ChunkedArray<T, MinSize, MaxSize>::Add(const T& Value, uint32& OutIndex)
{
	return *new (AddUninitialized(OutIndex)) T(Value);
}

template<typename T, uint32 MinSize, uint32 MaxSize>
T& FPow2ChunkedArray<T, MinSize, MaxSize>::Add(const T& Value)
{
	uint32 OutIndex;
	return *new (AddUninitialized(OutIndex)) T(Value);
}

template<typename T, uint32 MinSize, uint32 MaxSize>
T& FPow2ChunkedArray<T, MinSize, MaxSize>::Add(T&& Value)
{
	uint32 OutIndex;
	return *new (AddUninitialized(OutIndex)) T(MoveTemp(Value));
}

template<typename T, uint32 MinSize, uint32 MaxSize>
T& FPow2ChunkedArray<T, MinSize, MaxSize>::AddDefaulted()
{
	uint32 OutIndex;
	return *new (AddUninitialized(OutIndex)) T();
}

template<typename T, uint32 MinSize, uint32 MaxSize>
void FPow2ChunkedArray<T, MinSize, MaxSize>::GrowToNum(uint32 NewNum)
{
	// Single-threaded bulk grow (caller serializes growers, e.g. under an allocator lock). The grown
	// slots are UNINITIALIZED - the caller owns element lifetime (placement-new before use, and it must
	// ensure every slot below Size is in a destructible state before destruction/Reset). Buckets are
	// published with the same CAS as AddUninitialized, so concurrent lock-free readers of already
	// published elements stay safe; Size is a monotonic atomic bump.
	uint32 CurrentNum = Size;
	if (NewNum <= CurrentNum)
	{
		return;
	}
	const uint32 FirstBucket = GetBucketIndex(CurrentNum);
	const uint32 LastBucket = GetBucketIndex(NewNum - 1);
	check(LastBucket < BucketCount);
	for (uint32 BucketIndex = FirstBucket; BucketIndex <= LastBucket; ++BucketIndex)
	{
		volatile int64& BucketRef = Buckets[BucketIndex];
		if (!FPlatformAtomics::AtomicRead(&BucketRef))
		{
			void* NewPtr = FMemory::Malloc(GetBucketSize(BucketIndex) * sizeof(T), alignof(T));
			if (FPlatformAtomics::InterlockedCompareExchange(&BucketRef, int64(NewPtr), 0))
			{
				FMemory::Free(NewPtr);
			}
		}
	}
	Size = NewNum;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
void FPow2ChunkedArray<T, MinSize, MaxSize>::GrowToNumConstructed(uint32 NewNum, const T& InitValue)
{
	const uint32 CurrentNum = Size;
	if (NewNum <= CurrentNum)
	{
		return;
	}
	const uint32 FirstBucket = GetBucketIndex(CurrentNum);
	const uint32 LastBucket = GetBucketIndex(NewNum - 1);
	check(LastBucket < BucketCount);
	for (uint32 BucketIndex = FirstBucket; BucketIndex <= LastBucket; ++BucketIndex)
	{
		volatile int64& BucketRef = Buckets[BucketIndex];
		if (!FPlatformAtomics::AtomicRead(&BucketRef))
		{
			void* NewPtr = FMemory::Malloc(GetBucketSize(BucketIndex) * sizeof(T), alignof(T));
			if (FPlatformAtomics::InterlockedCompareExchange(&BucketRef, int64(NewPtr), 0))
			{
				FMemory::Free(NewPtr);
			}
		}
	}
	// Construct every new slot BEFORE the Size publish - the whole point of this primitive (see decl).
	for (uint32 Index = CurrentNum; Index < NewNum; ++Index)
	{
		new (GetSlotPtr(Index)) T(InitValue);
	}
	Size = NewNum;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
const T* FPow2ChunkedArray<T, MinSize, MaxSize>::GetPtr(uint32 Index) const
{
	if (Index >= Size)
	{
		return nullptr;
	}
	const uint32 BucketIndex = GetBucketIndex(Index);
	const T* BucketPtr = reinterpret_cast<const T*>(FPlatformAtomics::AtomicRead(&Buckets[BucketIndex]));
	return BucketPtr ? BucketPtr + (Index - GetBucketStart(BucketIndex)) : nullptr;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
const T& FPow2ChunkedArray<T, MinSize, MaxSize>::operator[](uint32 Index) const
{
	return GetElementAt(Index);
}

template<typename T, uint32 MinSize, uint32 MaxSize>
T& FPow2ChunkedArray<T, MinSize, MaxSize>::operator[](uint32 Index)
{
	return const_cast<T&>(GetElementAt(Index));
}

template<typename T, uint32 MinSize, uint32 MaxSize>
uint32 FPow2ChunkedArray<T, MinSize, MaxSize>::Num() const
{
	return Size;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
const T& FPow2ChunkedArray<T, MinSize, MaxSize>::GetElementAt(uint32 Index) const
{
	check(Index < Size);
	uint32 BucketIndex = GetBucketIndex(Index);
	uint32 BucketStart = GetBucketStart(BucketIndex);
	uint32 BucketOffset = Index - BucketStart;
	return reinterpret_cast<const T*>(Buckets[BucketIndex])[BucketOffset];
}

template<typename T, uint32 MinSize, uint32 MaxSize>
void* FPow2ChunkedArray<T, MinSize, MaxSize>::AddUninitialized(uint32& OutIndex)
{
	uint32 Index = Size++;
	uint32 BucketIndex = GetBucketIndex(Index);
	check(BucketIndex < BucketCount);

	volatile int64& BucketRef = Buckets[BucketIndex];
		
	int64 BucketRes = FPlatformAtomics::AtomicRead(&BucketRef);
	if (!BucketRes)
	{
		void* NewPtr = FMemory::Malloc(GetBucketSize(BucketIndex) * sizeof(T), alignof(T));
		BucketRes = FPlatformAtomics::InterlockedCompareExchange(&BucketRef, int64(NewPtr), 0);
		if (BucketRes)
		{
			FMemory::Free(NewPtr);
		}
		else
		{
			BucketRes = int64(NewPtr);
		}
	}

	uint32 BucketStart = GetBucketStart(BucketIndex);
	uint32 BucketOffset = Index - BucketStart;

	OutIndex = Index;

	return reinterpret_cast<T*>(BucketRes) + BucketOffset;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
uint32 FPow2ChunkedArray<T, MinSize, MaxSize>::GetBucketIndex(uint32 Index) const
{
	return uint32(FPlatformMath::FloorLog2(Index / 16 + 1));
}

template<typename T, uint32 MinSize, uint32 MaxSize>
uint32 FPow2ChunkedArray<T, MinSize, MaxSize>::GetBucketStart(uint32 BucketIndex) const
{
	return BucketIndex ? 16 * ((1 << BucketIndex) - 1) : 0;
}

template<typename T, uint32 MinSize, uint32 MaxSize>
uint32 FPow2ChunkedArray<T, MinSize, MaxSize>::GetBucketSize(uint32 BucketIndex) const
{
	return FPlatformMath::Max(MinSize, 1u << (BucketIndex + SkipCount));
}

}
