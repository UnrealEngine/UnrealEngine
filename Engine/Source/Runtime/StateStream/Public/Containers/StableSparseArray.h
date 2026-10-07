// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "HAL/PlatformAtomics.h"
#include "Pow2ChunkedArray.h"
#include "ChunkedBitArray.h"

namespace UE::StateStream::Private
{

/** Thread-safe sparse store whose elements never move, so pointers stay valid while others are added or
 *  removed. By default RemoveAt destructs the element. With bRecycleElements it stays constructed and a re-add
 *  assigns into it, so heap-owning payloads keep their capacity; freed slots hold their payload until the
 *  store is destroyed. */
template<typename T, bool bRecycleElements = false>
class TStableSparseArray
{
public:
	inline TStableSparseArray();
	inline ~TStableSparseArray();

	inline uint32 Add(const T& Value);
	inline void* AddUninitialized(uint32& OutIndex);
	inline void RemoveAt(uint32 Index);

	template <typename... ArgsType>
	inline uint32 Emplace(ArgsType&&... Args);

	/** Claim a slot and initialize it via InitFunc(T&). In recycle mode a reused slot arrives still
	 *  constructed, so InitFunc's assignments land in the element's existing heap capacity (this is
	 *  THE zero-allocation write path); fresh slots are default-constructed first. InitFunc runs
	 *  OUTSIDE the free-list lock on the exclusively claimed slot - heavy copies don't serialize
	 *  concurrent writers. */
	template <typename FuncType>
	inline uint32 EmplaceAndInit(FuncType&& InitFunc);

	inline T& operator[](uint32 Index);
	inline const T& operator[](uint32 Index) const;

	inline uint32 GetUsedCount() const;
	inline int32 Num() const;
	inline bool IsValidIndex(const int32 Index) const;
	inline const FChunkedBitArray& GetValidItems() const { return ValidItems; }

private:
	/** Claim a slot index: pop the free store or grow the tail. Valid bit + counter are published
	 *  under the lock (coherent with GetUsedCount). bOutIsConstructed reports whether the slot still
	 *  holds a live element (recycle-mode reuse) or is raw memory the caller must placement-new. */
	inline uint32 ClaimSlot(bool& bOutIsConstructed);

	/** Serializes free-list mutation and the coherent snapshot read in GetUsedCount.
	 *  Mutable so the const GetUsedCount can take it. */
	mutable UE::FMutex FreeListLock;
	FPow2ChunkedArray<T> Array;
	uint32 FirstFreeIndex = ~0u;       // intrusive free list head (default mode)
	TArray<uint32> FreeIndices;        // side free stack (recycle mode)
	volatile int32 NumItems = 0;
	FChunkedBitArray ValidItems;
};

template<typename T, bool bRecycleElements>
TStableSparseArray<T, bRecycleElements>::TStableSparseArray()
{
	// The intrusive free list lives in the freed elements' bytes; recycle mode doesn't need the room.
	static_assert(bRecycleElements || sizeof(T) >= sizeof(uint32));
	FirstFreeIndex = ~0u;
	NumItems = 0;
}

template<typename T, bool bRecycleElements>
TStableSparseArray<T, bRecycleElements>::~TStableSparseArray()
{
	if constexpr (!bRecycleElements)
	{
		// Intrusive free slots were destructed on removal and hold list links - reconstruct them so
		// the backing array's destructor can destruct every slot uniformly.
		if (!std::is_trivially_destructible_v<T>)
		{
			while (FirstFreeIndex != ~0u)
			{
				T& Element = Array[FirstFreeIndex];
				FirstFreeIndex = *reinterpret_cast<uint32*>(&Element);
				new (&Element) T();
			}
		}
	}
	// Recycle mode: every slot below Array.Num() (valid or parked) is constructed - the backing
	// array's destructor handles all of them.
	NumItems = 0;
}

template<typename T, bool bRecycleElements>
int32 TStableSparseArray<T, bRecycleElements>::Num() const
{
	return Array.Num();
}

template<typename T, bool bRecycleElements>
bool TStableSparseArray<T, bRecycleElements>::IsValidIndex(const int32 Index) const
{
	return ValidItems.IsSet(Index);
}

template<typename T, bool bRecycleElements>
uint32 TStableSparseArray<T, bRecycleElements>::ClaimSlot(bool& bOutIsConstructed)
{
	UE::TUniqueLock Lock(FreeListLock);

	// Try the free store first
	if constexpr (bRecycleElements)
	{
		if (!FreeIndices.IsEmpty())
		{
			const uint32 Index = FreeIndices.Pop(EAllowShrinking::No);
			ValidItems.SetBit(Index);
			FPlatformAtomics::InterlockedIncrement(&NumItems);
			bOutIsConstructed = true; // parked live element - assign into it
			return Index;
		}
	}
	else
	{
		if (FirstFreeIndex != ~0u && Array.Num() > 0)
		{
			const uint32 Index = FirstFreeIndex;
			// Unlink from the free list, mark valid and bump the counter - all under the
			// lock so the slot's {free-list membership, valid bit, NumItems} are coherent.
			FirstFreeIndex = *reinterpret_cast<uint32*>(&Array[Index]);
			ValidItems.SetBit(Index);
			FPlatformAtomics::InterlockedIncrement(&NumItems);
			bOutIsConstructed = false; // intrusive slots are destructed on removal
			return Index;
		}
	}

	// Grow path. The Array.Num() bump is under the same lock as the counter bump and validity bit, so
	// an observer (GetUsedCount) never sees the growth without the matching NumItems increment.
	// FChunkedBitArray grows pointer-stably (no realloc), so a concurrent lock-free IsValidIndex reader
	// is always safe.
	uint32 OutIndex;
	Array.AddUninitialized(OutIndex);
	ValidItems.PadToNum(OutIndex + 1);
	ValidItems.SetBit(OutIndex);
	FPlatformAtomics::InterlockedIncrement(&NumItems);
	bOutIsConstructed = false;
	return OutIndex;
}

template<typename T, bool bRecycleElements>
uint32 TStableSparseArray<T, bRecycleElements>::Add(const T& Value)
{
	bool bIsConstructed;
	const uint32 Index = ClaimSlot(bIsConstructed);
	if constexpr (bRecycleElements)
	{
		if (bIsConstructed)
		{
			Array[Index] = Value; // copy-assign: reuses the parked element's heap capacity
			return Index;
		}
	}
	new (&Array[Index]) T(Value);
	return Index;
}

template<typename T, bool bRecycleElements>
void* TStableSparseArray<T, bRecycleElements>::AddUninitialized(uint32& OutIndex)
{
	// Raw slots would let a caller placement-new OVER a parked live element (leaking its payload).
	static_assert(!bRecycleElements, "AddUninitialized bypasses element recycling - use Emplace/EmplaceAndInit in recycle mode");

	bool bIsConstructed;
	OutIndex = ClaimSlot(bIsConstructed);
	return &Array[OutIndex];
}

template<typename T, bool bRecycleElements>
void TStableSparseArray<T, bRecycleElements>::RemoveAt(uint32 Index)
{
	if constexpr (bRecycleElements)
	{
		// Keep the element constructed (its heap capacity is the whole point); just park the index.
		UE::TUniqueLock Lock(FreeListLock);
		ValidItems.ClearBit(Index);
		FreeIndices.Push(Index);
		FPlatformAtomics::InterlockedDecrement(&NumItems);
	}
	else
	{
		T& Element = Array[Index];
		Element.~T();

		// Link into the free list and drop the counter under the same lock, relinking BEFORE
		// the decrement. Otherwise a concurrent GetUsedCount could observe the slot already
		// removed from NumItems but not yet on the free list - counting it as live via
		// Array.Num() and tripping the UsedCount == NumItems invariant.
		UE::TUniqueLock Lock(FreeListLock);
		ValidItems.ClearBit(Index);
		*reinterpret_cast<uint32*>(&Element) = FirstFreeIndex;
		FirstFreeIndex = Index;
		FPlatformAtomics::InterlockedDecrement(&NumItems);
	}
}

template<typename T, bool bRecycleElements>
template <typename... ArgsType>
uint32 TStableSparseArray<T, bRecycleElements>::Emplace(ArgsType&&... Args)
{
	bool bIsConstructed;
	const uint32 Index = ClaimSlot(bIsConstructed);
	if constexpr (bRecycleElements)
	{
		if (bIsConstructed)
		{
			// Assign into the live element. A move-assigning T adopts the source's allocation (and
			// frees the parked one); use EmplaceAndInit with copy-assigns to fully reuse capacity.
			Array[Index] = T(Forward<ArgsType>(Args)...);
			return Index;
		}
	}
	new (&Array[Index]) T(Forward<ArgsType>(Args)...);
	return Index;
}

template<typename T, bool bRecycleElements>
template <typename FuncType>
uint32 TStableSparseArray<T, bRecycleElements>::EmplaceAndInit(FuncType&& InitFunc)
{
	bool bIsConstructed;
	const uint32 Index = ClaimSlot(bIsConstructed);
	if (!bIsConstructed)
	{
		new (&Array[Index]) T();
	}
	InitFunc(Array[Index]);
	return Index;
}

template<typename T, bool bRecycleElements>
T& TStableSparseArray<T, bRecycleElements>::operator[](uint32 Index)
{
	return Array[Index];
}

template<typename T, bool bRecycleElements>
const T& TStableSparseArray<T, bRecycleElements>::operator[](uint32 Index) const
{
	return Array[Index];
}

template<typename T, bool bRecycleElements>
uint32 TStableSparseArray<T, bRecycleElements>::GetUsedCount() const
{
	UE::TUniqueLock Lock(FreeListLock);
	uint32 UsedCount = Array.Num();
	if constexpr (bRecycleElements)
	{
		UsedCount -= FreeIndices.Num();
	}
	else
	{
		if (UsedCount > 0)
		{
			uint32 Index = FirstFreeIndex;
			while (Index != ~0u)
			{
				--UsedCount;
				Index = *(uint32*)&Array[Index];
			}
		}
	}
	check(UsedCount == static_cast<uint32>(FPlatformAtomics::AtomicRead(&NumItems)));
	return UsedCount;
}

}
