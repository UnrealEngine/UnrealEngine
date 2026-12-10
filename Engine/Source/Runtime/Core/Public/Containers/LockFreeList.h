// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainersFwd.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformMutex.h"
#include "HAL/PlatformProcess.h"
#include "HAL/ThreadSafeCounter.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Misc/NoopCounter.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/Function.h"

#include <atomic>

CORE_API DECLARE_LOG_CATEGORY_EXTERN(LogLockFreeList, Log, All);

// what level of checking to perform...normally checkLockFreePointerList but could be ensure or check
#if 1
	#define checkLockFreePointerList checkSlow
#else
	#if PLATFORM_WINDOWS
		#pragma warning(disable : 4706)
	#endif
	#define checkLockFreePointerList(x) ((x)||((*(char*)3) = 0))
#endif

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST

	CORE_API void DoTestCriticalStall();
	extern CORE_API int32 GTestCriticalStalls;

	inline void TestCriticalStall()
	{
		if (GTestCriticalStalls)
		{
			DoTestCriticalStall();
		}
	}
#else
	UE_FORCEINLINE_HINT void TestCriticalStall()
	{
	}
#endif

CORE_API void LockFreeTagCounterHasOverflowed();
CORE_API void LockFreeLinksExhausted(uint32 TotalNum);
CORE_API void* LockFreeAllocLinks(SIZE_T AllocSize);
CORE_API void LockFreeFreeLinks(SIZE_T AllocSize, void* Ptr);

#define MAX_LOCK_FREE_LINKS_AS_BITS (26)
#define MAX_LOCK_FREE_LINKS (1 << 26)

/**
 * Grow-only, index-addressed pool of instances of T that hands out stable 1-based indices instead of pointers.
 *
 * This is the allocator for instances of T used by FLockFreeLinkPolicy::LinkAllocator and others. It lets callers
 * refer to an instance of T by a small integer index rather than a 64-bit pointer. Storage is a fixed array of up
 * to MaxBlocks page pointers; each page holds ItemsPerPage instances of T and is allocated lazily when the next
 * allocation index reaches that page. The pages that hold instances of T, once allocated, are never freed in the
 * lifetime of the process.
 * 
 * TODO: Deallocate all pages when the Allocator is destructed.
 * 
 * This class does not provide a freelist; items are recycled by higher layers, not by this class.
 * Index 0 is reserved as the representation of nullptr, so valid indices start at 1.
 *
 * @tparam T             The pooled element type.
 * @tparam MaxTotalItems Hard upper bound on the number of items; exhausting it is fatal (LockFreeLinksExhausted).
 * @tparam ItemsPerPage  Number of T's per lazily-allocated page.
 */
template<class T, unsigned int MaxTotalItems, unsigned int ItemsPerPage>
class TLockFreeAllocOnceIndexedAllocator
{
	enum
	{
		/** Number of page slots needed to cover MaxTotalItems, rounded up. */
		MaxBlocks = (MaxTotalItems + ItemsPerPage - 1) / ItemsPerPage
	};
public:

	/** Initializes the empty pool: reserves index 0 as null and clears every page pointer (pages are allocated on demand). */
	[[nodiscard]] TLockFreeAllocOnceIndexedAllocator()
	{
		NextIndex.Increment(); // skip the null ptr
		for (uint32 Index = 0; Index < MaxBlocks; Index++)
		{
			Pages[Index] = nullptr;
		}
	}

	/**
	 * Reserves a contiguous run of Count fresh items and returns the index of the first one. Atomically bumps the shared
	 * NextIndex, default-constructs each reserved item in place (allocating pages as needed), and calls
	 * LockFreeLinksExhausted (fatal) if the pool would overflow MaxTotalItems.
	 *
	 * @param Count Number of consecutive items to reserve.
	 * @return The index of the first reserved item; the run spans [return, return + Count).
	 */
	inline uint32 Alloc(uint32 Count = 1)
	{
		uint32 FirstItem = NextIndex.Add(Count);
		if (FirstItem + Count > MaxTotalItems)
		{
			LockFreeLinksExhausted(MaxTotalItems);
		}
		for (uint32 CurrentItem = FirstItem; CurrentItem < FirstItem + Count; CurrentItem++)
		{
			::new (GetRawItem(CurrentItem)) T();
		}
		return FirstItem;
	}
	/**
	 * Resolves a previously-allocated index to its stable T* (the index -> pointer indirection callers rely on).
	 * The item is expected to already exist; only index 0 returns nullptr, calling GetItem on out-of-range or
	 * not-yet-allocated indices is a bug and asserts.
	 *
	 * @param Index An index returned by Alloc, or 0 for the null item.
	 * @return Pointer to the item, or nullptr when Index is 0.
	 */
	[[nodiscard]] inline T* GetItem(uint32 Index)
	{
		if (!Index)
		{
			return nullptr;
		}
		uint32 BlockIndex = Index / ItemsPerPage;
		uint32 SubIndex = Index % ItemsPerPage;
		checkLockFreePointerList(Index < (uint32)NextIndex.GetValue() && Index < MaxTotalItems && BlockIndex < MaxBlocks && Pages[BlockIndex].load(std::memory_order_relaxed));
		return Pages[BlockIndex].load(std::memory_order_relaxed) + SubIndex;
	}

private:
	/** Return the storage location for Index, lazily allocating the containing page. Threadsafe, using atomics. */
	[[nodiscard]] void* GetRawItem(uint32 Index)
	{
		uint32 BlockIndex = Index / ItemsPerPage;
		uint32 SubIndex = Index % ItemsPerPage;
		checkLockFreePointerList(Index && Index < (uint32)NextIndex.GetValue() && Index < MaxTotalItems && BlockIndex < MaxBlocks);

		if (!Pages[BlockIndex].load(std::memory_order_relaxed))
		{
			T* NewBlock = (T*)LockFreeAllocLinks(ItemsPerPage * sizeof(T));
			checkLockFreePointerList(IsAligned(NewBlock, alignof(T)));
			T* ExpectedValue = nullptr;
			if (!Pages[BlockIndex].compare_exchange_strong(ExpectedValue, NewBlock))
			{
				// we lost discard block
				checkLockFreePointerList(Pages[BlockIndex].load(std::memory_order_relaxed) && Pages[BlockIndex].load(std::memory_order_relaxed) != NewBlock);
				LockFreeFreeLinks(ItemsPerPage * sizeof(T), NewBlock);
			}
			else
			{
				checkLockFreePointerList(Pages[BlockIndex].load(std::memory_order_relaxed));
			}
		}
		return (void*)(Pages[BlockIndex].load(std::memory_order_relaxed) + SubIndex);
	}

	/** Index bumped for allocation; atomically advanced by Alloc. Starts at 1 (0 represents nullptr). */
	alignas(PLATFORM_CACHE_LINE_SIZE) FThreadSafeCounter NextIndex;

	/** Lazily-allocated pages of ItemsPerPage T instances; Pages[i] is null until Alloc'd from, then never freed. */
	alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<T*> Pages[MaxBlocks];
};

namespace UE::LockFreeList
{

/**
 * Stateless allocator that forwards to FMemory, for use as the default AllocatorType in containers that instantiate
 * an instance of their AllocatorType.
 */
struct FMemoryWrapper
{
	static void* Malloc(SIZE_T Size, uint32 Alignment)
	{
		return FMemory::Malloc(Size, Alignment);
	}
	static void Free(void* Ptr)
	{
		FMemory::Free(Ptr);
	}
};

} // namespace UE::LockFreeList


#define MAX_TagBitsValue (uint64(1) << (64 - MAX_LOCK_FREE_LINKS_AS_BITS))


/**
 * A uint64 value that represents a pointer along with state data stored within the bits of the pointer.
 * 
 * The pointer value is encoded as an unsigned integer index within MAX_LOCK_FREE_LINKS_AS_BITS bits. Converting this
 * index to a 64-bit pointer is handled by an external system such as TLockFreeAllocOnceIndexedAllocator.
 * 
 * The state data occupies the remaining (64 - MAX_LOCK_FREE_LINKS_AS_BITS) bits. These bits provide:
 *    * A pointer-usage counter that is used to prevent ABA bugs in lock-free containers.
 *    * Other state that can be used for any purpose.
 * The number of bits used for the counter versus the state is decided by function arguments or function template
 * arguments on the member functions used to read the Counter and State.
 * 
 */
MS_ALIGN(8)
struct FIndexedPointer
{
	[[nodiscard]] UE_FORCEINLINE_HINT uint32 GetPtr() const
	{
		return uint32(Ptrs.load(std::memory_order_relaxed) & (MAX_LOCK_FREE_LINKS - 1));
	}

	[[nodiscard]] UE_FORCEINLINE_HINT uint64 GetCounterAndState() const
	{
		return (Ptrs.load(std::memory_order_relaxed) >> MAX_LOCK_FREE_LINKS_AS_BITS);
	}

	template<uint64 TABAInc>
	[[nodiscard]] UE_FORCEINLINE_HINT uint64 GetState() const
	{
		return GetCounterAndState() & (TABAInc - 1);
	}

	inline bool InterlockedCompareExchange(const FIndexedPointer& Exchange, const FIndexedPointer& Comparand)
	{
		TestCriticalStall();
		uint64 Expected = Comparand.Ptrs.load(std::memory_order_relaxed);
		return Ptrs.compare_exchange_strong(Expected, Exchange.Ptrs.load(std::memory_order_relaxed), std::memory_order_acq_rel, std::memory_order_relaxed);
	}

	[[nodiscard]] UE_FORCEINLINE_HINT bool operator==(const FIndexedPointer& Other) const
	{
		return Ptrs.load(std::memory_order_relaxed) == Other.Ptrs.load(std::memory_order_relaxed);
	}
	[[nodiscard]] UE_FORCEINLINE_HINT bool operator!=(const FIndexedPointer& Other) const
	{
		return Ptrs.load(std::memory_order_relaxed) != Other.Ptrs.load(std::memory_order_relaxed);
	}

	// This section contains non-threadsafe setters that should only be called on variables not shared with other threads.
	// After these are used on an unshared variable, that variable should be copied to the shared variable using
	// InterlockedCompareExchange.

	/**
	 * Clears all three of pointer, counter, and state. Should not be called on instances that could still be in use
	 * concurrently, e.g. do not call this on recycled links. Use SetPtr instead, so that the counter is preserved.
	 */
	void Init()
	{
		static_assert(((MAX_LOCK_FREE_LINKS - 1) & MAX_LOCK_FREE_LINKS) == 0, "MAX_LOCK_FREE_LINKS must be a power of two");
		Ptrs.store(0, std::memory_order_relaxed);
	}

	/** Non-threadsafe setter for all bits of the IndexedPointer. */
	inline void SetAll(uint32 Ptr, uint64 CounterAndState)
	{
		checkLockFreePointerList(Ptr < MAX_LOCK_FREE_LINKS && CounterAndState < (uint64(1) << (64 - MAX_LOCK_FREE_LINKS_AS_BITS)));
		Ptrs.store(uint64(Ptr) | (CounterAndState << MAX_LOCK_FREE_LINKS_AS_BITS), std::memory_order_relaxed);
	}

	/** Non-threadsafe setter for all bits of the IndexedPointer, read from a snapshot of another IndexedPointer. */
	inline void AtomicRead(const FIndexedPointer& Other)
	{
		checkLockFreePointerList(IsAligned(&Ptrs, 8) && IsAligned(&Other.Ptrs, 8));
		Ptrs.store(Other.Ptrs.load(std::memory_order_acquire), std::memory_order_relaxed);
		TestCriticalStall();
	}

	/** Non-threadsafe setter for the pointers bits of the IndexedPointer; the counter and state bits are preserved. */
	UE_FORCEINLINE_HINT void SetPtr(uint32 To)
	{
		SetAll(To, GetCounterAndState());
	}

	/** Non-threadsafe setter for the counter and state bits of the IndexedPointer; the pointer bits are preserved. */
	UE_FORCEINLINE_HINT void SetCounterAndState(uint64 To)
	{
		SetAll(GetPtr(), To);
	}

	/**
	 * Non-threadsafe (*this=a+b) operation for the counter bits of this; the pointer bits are preserved.
	 * Caller must provide the correctly-shifted TABAInc value so that the state bits are
	 * preserved (e.g. if the number of state bits is p, TABAInc must be a multiple of (1 << p)).
	 */
	inline void AdvanceCounterAndState(const FIndexedPointer& From, uint64 TABAInc)
	{
		SetCounterAndState(From.GetCounterAndState() + TABAInc);
		if (UNLIKELY(GetCounterAndState() < From.GetCounterAndState()))
		{
			// this is not expected to be a problem and it is not expected to happen very often. When it does happen, we will sleep as an extra precaution.
			LockFreeTagCounterHasOverflowed();
		}
	}

	/** Non-threadsafe setter for the state bits of the IndexedPointer; pointer and counter bits are preserved. */
	template<uint64 TABAInc>
	inline void SetState(uint64 Value)
	{
		checkLockFreePointerList(Value < TABAInc);
		SetCounterAndState((GetCounterAndState() & ~(TABAInc - 1)) | Value);
	}

private:
	std::atomic<uint64> Ptrs;

} GCC_ALIGN(8);

namespace UE::LockFreeList::Private
{

/**
 * An atomic uint64 that is used to represent a pointer, and also stores a counter in the low bits of the pointer.
 * The low bits used are the bits that are required to be 0 in the aligned pointer; this class requires that all
 * pointers it represents be aligned to RequiredAlignment so it can use those bits for counter bits.
 * 
 * The counter bits are intended for use in lockless container algorithms that use InterlockedCompareExchange while
 * loops. InterlockedCompareExchange while loops have a vulnerability to ABA problems that we have to handle with
 * a counter. An ABA problem means that we initially see the head of a list as A, then something pops it to B, which
 * means we should abort the exchange, but then something pops B and pushes A back to head, so we now have AC instead
 * of ABC, and a naive comparison against A would not detect this change. So we use a counter to make AC into A'C
 * instead, with A' != A even though Pointer(A') == Pointer(A).
 */
struct FPointerWithABACounterLowBits
{
	static constexpr uint64 RequiredAlignment = 16;
	static constexpr uint64 CounterBitMask = RequiredAlignment - 1;
	static constexpr uint64 MaxCounterValue = CounterBitMask;

	[[nodiscard]] uint64 GetPtr() const
	{
		return Bits.load(std::memory_order_relaxed) & ~CounterBitMask;
	}

	[[nodiscard]] uint64 GetCounter() const
	{
		return Bits.load(std::memory_order_relaxed) & CounterBitMask;
	}

	bool InterlockedCompareExchange(const FPointerWithABACounterLowBits& Exchange, const FPointerWithABACounterLowBits& Expected)
	{
		uint64 ExpectedBits = Expected.Bits.load(std::memory_order_relaxed);
		uint64 ExchangeBits = Exchange.Bits.load(std::memory_order_relaxed);
		return Bits.compare_exchange_strong(ExpectedBits, ExchangeBits,
			std::memory_order_acq_rel /* success memory order */,
			std::memory_order_relaxed) /* failure memory order */;
	}

	// This section contains non-threadsafe setters that should only be called on variables not shared with other threads.
	// After these are used on an unshared variable, that variable should be copied to the shared variable using
	// InterlockedCompareExchange.

	/** Non-threadsafe setter for all bits of the Pointer. */
	void SetAll(uint64 Ptr, uint64 Counter)
	{
		checkLockFreePointerList((Ptr & CounterBitMask) == 0);
		checkLockFreePointerList((Counter & ~CounterBitMask) == 0);
		Bits.store((Ptr & ~CounterBitMask) | (Counter & CounterBitMask), std::memory_order_relaxed);
	}

	/** Non-threadsafe setter for all bits of the Pointer, read from a snapshot of another Pointer. */
	void SetAll(const FPointerWithABACounterLowBits& Other)
	{
		Bits.store(Other.Bits.load(std::memory_order_acquire), std::memory_order_relaxed);
	}

	/** Non-threadsafe setter for all bits of the Pointer, clearing them to the initial constructed state. */
	void ResetAll()
	{
		Bits.store(0, std::memory_order_relaxed);
	}

	/** Non-threadsafe setter for the pointers bits of the Pointer; the counter bits are preserved. */
	void SetPtr(uint64 Ptr)
	{
		SetAll(Ptr, GetCounter());
	}

	/** Non-threadsafe setter for the counter bits of the Pointer; the pointer bits are preserved. */
	void SetCounter(uint64 Counter)
	{
		SetAll(GetPtr(), Counter);
	}

	/**
	 * Non-threadsafe increment for the counter bits of the Pointer; the pointer bits are preserved.
	 * Counter might overflow; caller is responsible for detecting and handling overflow.
	 * Returns the value before increment, this value can be used to detect overflow.
	 */
	uint64 IncrementCounter()
	{
		uint64 OldCounter = GetCounter();
		SetCounter((OldCounter + 1) & CounterBitMask);
		return OldCounter;
	}

private:
	std::atomic<uint64> Bits{ 0 };
} GCC_ALIGN(8);

} // namespace UE::LockFreeList::Private

/**
 * A single link (aka node) in lock-free containers: has a user payload pointer plus the links used to chain links
 * together.
 *
 * Raw pointers to links are not stored persistently in active containers; they are stored as a uint32 index
 * and converted to a raw pointer in a temporary variable when needed. Lists of freed links that will be resused
 * for future allocations are the exception: they are stored as FIndexedLockFreeLink*.
 * 
 * A link provides two independent "next" links because different containers need different guarantees. The LIFO/stack
 * containers need ABA protection only on the head of the list, so they store their next pointers through the simple
 * SingleNext. The FIFO queue needs ABA protection on every next pointer, so store their next pointers through the
 * ABA-protected DoubleNext.
 */
struct FIndexedLockFreeLink
{
	/**
	 * "Pointer" to the next link in the container for containers that need ABA-safe protection on every pointer.
	 * When on a freelist rather than in an active container, the Index bits are cleared to nullptr, but the ABA bits
	 * are preserved from their last use.
	 */
	FIndexedPointer     DoubleNext;

	/**
	 * The user value carried by this node while it is live in an active container. While the node is free/recycled
	 * this field is reused by the TLS bundle allocator to chain free nodes: it holds the next-in-freelist
	 * FIndexedLockFreeLink*.
	 */
	std::atomic<void*>  Payload;

	/**
	 * Plain "next" link (a bare uint32 index, no ABA counter). Used as the next pointer by the LIFO/stack lists
	 * (such as FLockFreePointerListLIFORoot), where the ABA counter lives in the list head rather than in each node.
	 */
	std::atomic<uint32> SingleNext;
};

/**
 * The containers in this file are represented as linked lists, with extra data in the pointers between links (aka
 * nodes aka elements) that prevents the ABA problems that otherwise occur in lockless containers. This policy class
 * centralizes the types and allocation functions for those links. If we ever need different options for how the links
 * and ABA counters are implemented, it could be made into a template argument used by the containers.
 */
struct FLockFreeLinkPolicy
{
	enum
	{
		/**
		 * Number of bits that store the index (convertable to a pointer) in a TDoublePtr. The index occupies the low
		 * MAX_LOCK_FREE_LINKS_AS_BITS bits of the TDoublePtr.
		 */
		MAX_BITS_IN_TLinkPtr = MAX_LOCK_FREE_LINKS_AS_BITS
	};

	/**
	 * An atomically-swappable pointer to a link. Packs a link index plus an ABA counter/state into a single
	 * 64-bit atomic. This is the type the containers use for atomic CompareAndSwap operations on their head,
	 * tail, or next pointers.
	 */
	typedef FIndexedPointer TDoublePtr;

	/**
	 * The type that holds the data for a link: the payload plus the DoubleNext / SingleNext links used to
	 * chain TLinks together. Obtained from a TLinkPtr via DerefLink().
	 */
	typedef FIndexedLockFreeLink TLink;

	/**
	 * A "pointer" to a TLink. It is a 32-bit index into LinkAllocator rather than a raw pointer. This smaller size
	 * than intptr_t is important because it lets us pack the pointer bits plus many counter bits into a single
	 * 64-bit atomic in TDoublePtr. 0 represents nullptr.
	 */
	typedef uint32 TLinkPtr;

	/**
	 * The type of the allocator and lookup provider for TLinks. It allocates a TLink and returns an TLinkPtr index
	 * that references it, and it provides a function to return the raw TLink* for a TLinkPtr. The TLinks it allocates
	 * are never freed in the lifetime of the process, and the lookup or TLinkPtr -> TLink* is threadsafe, lockless,
	 * and uncontended.
	 */
	typedef TLockFreeAllocOnceIndexedAllocator<FIndexedLockFreeLink, MAX_LOCK_FREE_LINKS, 16384> TAllocator;

	/** Return the TLink* raw pointer represented by a TLinkPtr. */
	[[nodiscard]] static UE_FORCEINLINE_HINT FIndexedLockFreeLink* DerefLink(TLinkPtr Ptr)
	{
		return LinkAllocator.GetItem(Ptr);
	}

	/**
	 * Allocate a TLink, threadsafely and performantly, batched and cached with a freepool but ultimately from
	 * LinkAllocator.  Containers call this in Push(); returns a non-null TLinkPtr.
	 */
	CORE_API static uint32 AllocLockFreeLink();

	/** Return a TLink to the freepool. Called from Pop()/PopAll() paths after reading the payload. */
	CORE_API static void FreeLockFreeLink(uint32 Item);

	/** The single, process-wide storage of all TLinks, see comment on TAllocator. */
	CORE_API static TAllocator LinkAllocator;
};

namespace UE::LockFreeList::Private
{

/**
 * The internal helper class used by the public containers in this file. Its data is a single atomic head that points
 * to a chain of links.
 *
 * This class manages only the next pointer elements of TLinks; it does not manage the user Payload.
 * All operations are while-racedetected-retry CompareAndExchange loops: read Head, advance its counter so a stale
 * competing CAS cannot succeed, then InterlockedCompareExchange the new Head into place, looping on failure.
 *
 * @tparam TPaddingForCacheContention Alignment applied to Head so it can sit on its own cache line, avoiding false
 *                                    sharing with neighboring data.
 * @tparam TABAInc                    Amount the ABA counter is advanced per operation. It must be a power of two; when
 *                                    it is > 1 the low log2(TABAInc) bits of the counter word are repurposed as
 *                                    caller-defined state (see GetState/SetState, PushIf, PopAllAndChangeState),
 *                                    which higher layers use e.g. to implement a closable list.
 */
template<int TPaddingForCacheContention, uint64 TABAInc = 1>
class FLockFreePointerListLIFORoot
{
	UE_NONCOPYABLE(FLockFreePointerListLIFORoot)

	typedef FLockFreeLinkPolicy::TDoublePtr TDoublePtr;
	typedef FLockFreeLinkPolicy::TLink TLink;
	typedef FLockFreeLinkPolicy::TLinkPtr TLinkPtr;

public:
	[[nodiscard]] inline FLockFreePointerListLIFORoot()
	{
		// We want to make sure we have quite a lot of extra counter values to avoid the ABA problem. This could probably be relaxed, but eventually it will be dangerous. 
		// The question is "how many queue operations can a thread starve for".
		static_assert(MAX_TagBitsValue / TABAInc >= (1 << 23), "risk of ABA problem");
		static_assert((TABAInc & (TABAInc - 1)) == 0, "must be power of two");
		Reset();
	}

	void Reset()
	{
		Head.Init();
	}

	void Push(TLinkPtr Item)
	{
		while (true)
		{
			TDoublePtr LocalHead;
			LocalHead.AtomicRead(Head);
			TDoublePtr NewHead;
			NewHead.AdvanceCounterAndState(LocalHead, TABAInc);
			NewHead.SetPtr(Item);
			FLockFreeLinkPolicy::DerefLink(Item)->SingleNext.store(LocalHead.GetPtr(), std::memory_order_relaxed);
			if (Head.InterlockedCompareExchange(NewHead, LocalHead))
			{
				break;
			}
		}
	}

	bool PushIf(TFunctionRef<TLinkPtr(uint64)> ProvideItemIfOKToPush)
	{
		static_assert(TABAInc > 1, "method should not be used for lists without state");
		while (true)
		{
			TDoublePtr LocalHead;
			LocalHead.AtomicRead(Head);
			uint64 LocalState = LocalHead.GetState<TABAInc>();
			TLinkPtr Item = ProvideItemIfOKToPush(LocalState);
			if (!Item)
			{
				return false;
			}

			TDoublePtr NewHead;
			NewHead.AdvanceCounterAndState(LocalHead, TABAInc);
			FLockFreeLinkPolicy::DerefLink(Item)->SingleNext.store(LocalHead.GetPtr(), std::memory_order_relaxed);
			NewHead.SetPtr(Item);
			if (Head.InterlockedCompareExchange(NewHead, LocalHead))
			{
				break;
			}
		}
		return true;
	}

	TLinkPtr Pop()
	{
		TLinkPtr Item = 0;
		while (true)
		{
			TDoublePtr LocalHead;
			LocalHead.AtomicRead(Head);
			Item = LocalHead.GetPtr();
			if (!Item)
			{
				break;
			}
			TDoublePtr NewHead;
			NewHead.AdvanceCounterAndState(LocalHead, TABAInc);
			TLink* ItemP = FLockFreeLinkPolicy::DerefLink(Item);
			NewHead.SetPtr(ItemP->SingleNext.load(std::memory_order_relaxed));
			if (Head.InterlockedCompareExchange(NewHead, LocalHead))
			{
				ItemP->SingleNext.store(0, std::memory_order_relaxed);
				break;
			}
		}
		return Item;
	}

	TLinkPtr PopAll()
	{
		TLinkPtr Item = 0;
		while (true)
		{
			TDoublePtr LocalHead;
			LocalHead.AtomicRead(Head);
			Item = LocalHead.GetPtr();
			if (!Item)
			{
				break;
			}
			TDoublePtr NewHead;
			NewHead.AdvanceCounterAndState(LocalHead, TABAInc);
			NewHead.SetPtr(0);
			if (Head.InterlockedCompareExchange(NewHead, LocalHead))
			{
				break;
			}
		}
		return Item;
	}

	TLinkPtr PopAllAndChangeState(TFunctionRef<uint64(uint64)> StateChange)
	{
		static_assert(TABAInc > 1, "method should not be used for lists without state");
		TLinkPtr Item = 0;
		while (true)
		{
			TDoublePtr LocalHead;
			LocalHead.AtomicRead(Head);
			Item = LocalHead.GetPtr();
			TDoublePtr NewHead;
			NewHead.AdvanceCounterAndState(LocalHead, TABAInc);
			NewHead.SetState<TABAInc>(StateChange(LocalHead.GetState<TABAInc>()));
			NewHead.SetPtr(0);
			if (Head.InterlockedCompareExchange(NewHead, LocalHead))
			{
				break;
			}
		}
		return Item;
	}

	[[nodiscard]] UE_FORCEINLINE_HINT bool IsEmpty() const
	{
		return !Head.GetPtr();
	}

	[[nodiscard]] inline uint64 GetState() const
	{
		TDoublePtr LocalHead;
		LocalHead.AtomicRead(Head);
		return LocalHead.GetState<TABAInc>();
	}

private:
	alignas(TPaddingForCacheContention) TDoublePtr Head;
};

/**
 * Baseclass for threadsafe lockless STACK containers that store pointers to instances of T and support Push and Pop
 * functions. Push and Pop on containers of this type behave as Last-In-First-Out, also known as a Stack. Memory is
 * not owned for the instances of T; the caller is responsible for memory management.
 * 
 * @tparam TPaddingForCacheContention Alignment applied to the container's data so it can sit on its own cache line,
 *                                    avoiding false sharing with neighboring data. 
 * @tparam TABAInc                    Specifies the number of state bits that are stored in the head pointer. The
 *                                    state bits can encode for example whether the container is in a "closed" state.
 *                                    TABAInc is the 2^(the number of bits), e.g. 0 bits -> TABAInc == 1,
 *                                    1 bit -> TABAInc == 2.
 */
template<class T, int TPaddingForCacheContention, uint64 TABAInc = 1>
class FLockFreePointerListLIFOBase
{
	UE_NONCOPYABLE(FLockFreePointerListLIFOBase)

	typedef FLockFreeLinkPolicy::TDoublePtr TDoublePtr;
	typedef FLockFreeLinkPolicy::TLink TLink;
	typedef FLockFreeLinkPolicy::TLinkPtr TLinkPtr;

public:
	[[nodiscard]] FLockFreePointerListLIFOBase() = default;

	~FLockFreePointerListLIFOBase()
	{
		while (Pop()) {};
	}

	void Reset()
	{
		while (Pop()) {};
		RootList.Reset();
	}

	void Push(T* InPayload)
	{
		TLinkPtr Item = FLockFreeLinkPolicy::AllocLockFreeLink();
		FLockFreeLinkPolicy::DerefLink(Item)->Payload.store(InPayload, std::memory_order_relaxed);
		RootList.Push(Item);
	}

	bool PushIf(T* InPayload, TFunctionRef<bool(uint64)> OkToPush)
	{
		TLinkPtr Item = 0;

		auto ProvideItemIfOKToPush = [&OkToPush, InPayload, &Item](uint64 State)->TLinkPtr
		{
			if (OkToPush(State))
			{
				if (!Item)
				{
					Item = FLockFreeLinkPolicy::AllocLockFreeLink();
					FLockFreeLinkPolicy::DerefLink(Item)->Payload.store(InPayload, std::memory_order_relaxed);
				}
				return Item;
			}
			return 0;
		};
		if (!RootList.PushIf(ProvideItemIfOKToPush))
		{
			if (Item)
			{
				// we allocated the link, but it turned out that the list was closed
				FLockFreeLinkPolicy::FreeLockFreeLink(Item);
			}
			return false;
		}
		return true;
	}


	[[nodiscard]] T* Pop()
	{
		TLinkPtr Item = RootList.Pop();
		T* Result = nullptr;
		if (Item)
		{
			Result = (T*)FLockFreeLinkPolicy::DerefLink(Item)->Payload.load(std::memory_order_relaxed);
			FLockFreeLinkPolicy::FreeLockFreeLink(Item);
		}
		return Result;
	}

	template <typename ContainerType>
	void PopAll(ContainerType& OutContainer)
	{
		TLinkPtr Links = RootList.PopAll();
		while (Links)
		{
			TLink* LinksP = FLockFreeLinkPolicy::DerefLink(Links);
			OutContainer.Add((T*)LinksP->Payload.load(std::memory_order_relaxed));
			TLinkPtr Del = Links;
			Links = LinksP->SingleNext.load(std::memory_order_relaxed);
			FLockFreeLinkPolicy::FreeLockFreeLink(Del);
		}
	}

	template <typename FunctorType>
	void PopAllAndApply(FunctorType InFunctor)
	{
		TLinkPtr Links = RootList.PopAll();
		while (Links)
		{
			TLink* LinksP = FLockFreeLinkPolicy::DerefLink(Links);
			InFunctor((T*)LinksP->Payload.load(std::memory_order_relaxed));
			TLinkPtr Del = Links;
			Links = LinksP->SingleNext.load(std::memory_order_relaxed);
			FLockFreeLinkPolicy::FreeLockFreeLink(Del);
		}
	}

	template <typename ContainerType>
	void PopAllAndChangeState(ContainerType& OutContainer, TFunctionRef<uint64(uint64)> StateChange)
	{
		TLinkPtr Links = RootList.PopAllAndChangeState(StateChange);
		while (Links)
		{
			TLink* LinksP = FLockFreeLinkPolicy::DerefLink(Links);
			OutContainer.Add((T*)LinksP->Payload.load(std::memory_order_relaxed));
			TLinkPtr Del = Links;
			Links = LinksP->SingleNext.load(std::memory_order_relaxed);
			FLockFreeLinkPolicy::FreeLockFreeLink(Del);
		}
	}

	[[nodiscard]] UE_FORCEINLINE_HINT bool IsEmpty() const
	{
		return RootList.IsEmpty();
	}

	[[nodiscard]] UE_FORCEINLINE_HINT uint64 GetState() const
	{
		return RootList.GetState();
	}

private:

	FLockFreePointerListLIFORoot<TPaddingForCacheContention, TABAInc> RootList;
};

/**
 * Baseclass for threadsafe lockless QUEUE containers that store pointers to instances of T and support Push and Pop
 * functions. Push and Pop on containers of this type behave as First-In-First-Out, also known as a Queue. Memory is
 * not owned for the instances of T; the caller is responsible for memory management.
 *
 * @tparam TPaddingForCacheContention Alignment applied to the container's data so it can sit on its own cache line,
 *                                    avoiding false sharing with neighboring data.
 * @tparam TABAInc                    Specifies the number of state bits that are stored in the head pointer. The
 *                                    state bits can encode for example whether the container is in a "closed" state.
 *                                    TABAInc is the 2^(the number of bits), e.g. 0 bits -> TABAInc == 1,
 *                                    1 bit -> TABAInc == 2.
 */
template<class T, int TPaddingForCacheContention, uint64 TABAInc = 1>
class FLockFreePointerFIFOBase
{
	UE_NONCOPYABLE(FLockFreePointerFIFOBase)

	typedef FLockFreeLinkPolicy::TDoublePtr TDoublePtr;
	typedef FLockFreeLinkPolicy::TLink TLink;
	typedef FLockFreeLinkPolicy::TLinkPtr TLinkPtr;
public:

	[[nodiscard]] inline FLockFreePointerFIFOBase()
	{
		// We want to make sure we have quite a lot of extra counter values to avoid the ABA problem. This could probably be relaxed, but eventually it will be dangerous. 
		// The question is "how many queue operations can a thread starve for".
		static_assert(TABAInc <= 65536, "risk of ABA problem");
		static_assert((TABAInc & (TABAInc - 1)) == 0, "must be power of two");

		Head.Init();
		Tail.Init();
		TLinkPtr Stub = FLockFreeLinkPolicy::AllocLockFreeLink();
		Head.SetPtr(Stub);
		Tail.SetPtr(Stub);
	}

	~FLockFreePointerFIFOBase()
	{
		while (Pop()) {};
		FLockFreeLinkPolicy::FreeLockFreeLink(Head.GetPtr());
	}

	void Push(T* InPayload)
	{
		// Push in a lock-free queue is complicated because a push operation has to modify two disjoint
		// variables: the Tail pointer of the container and the Next pointer of the previous tail.
		//
		// It is implemented in two atomic steps that can be run individually; each one leaves the queue in a valid
		// state.
		// Step1: Set the next pointer of the previous actual tail to point to the new actual tail.
		// Step2: Set the container's tail pointer to point to the new actual tail.
		// 
		// After Step1 is executed and until Step2 is executed, we are only guaranteed that the container's tail
		// pointer points to either the last or next-to-last element in the list. The invariant of a lockless queue is
		// therefore relaxed from a normal queue's invariant: instead of tail pointing to the last element of the list,
		// tail points either to the last element or to the next-to-last element.
		// 
		// Every Push and Pop operation on the queue first checks for whether the tail pointer is pointing to the actual
		// tail, and moves it to its next pointer if not, executing Step2 that some other thread may not have reached
		// yet.

		TLinkPtr Item = FLockFreeLinkPolicy::AllocLockFreeLink();
		FLockFreeLinkPolicy::DerefLink(Item)->Payload.store(InPayload, std::memory_order_relaxed);
		TDoublePtr LocalTail;
		while (true)
		{
			LocalTail.AtomicRead(Tail);
			TLink* LocalTailP = FLockFreeLinkPolicy::DerefLink(LocalTail.GetPtr());
			TDoublePtr LocalNext;
			LocalNext.AtomicRead(LocalTailP->DoubleNext);

			// To improve performance during heavy contention, check whether Tail has already been modified by another
			// thread while we were reading memory from LocalTailP->DoubleNext and if so, skip the relatively expensive call to
			// InterlockedCompareExchange that is then guaranteed to fail.
			TDoublePtr TestLocalTail;
			TestLocalTail.AtomicRead(Tail);
			if (TestLocalTail == LocalTail)
			{
				// Decide whether we have a non-completed Step2 after another thread's completion of Step1: we decide
				// this based on whether the container's tail pointer has a non-null next pointer (and is therefore not
				// the actual tail).
				if (LocalNext.GetPtr())
				{
					// If we have detected a non-completed Step2, go ahead and try to complete the other thread's Step2
					// ourselves rather than waiting for that potentially frozen other thread to do it.
					TestCriticalStall();
					TDoublePtr NewTail;
					NewTail.AdvanceCounterAndState(LocalTail, TABAInc);
					NewTail.SetPtr(LocalNext.GetPtr());
					Tail.InterlockedCompareExchange(NewTail, LocalTail);
				}
				else
				{
					// Otherwise, the container's tail pointer is the actual tail, and we can try to execute our Step1:
					// link in our new item into its next pointer. If we succeed, then we break out of the loop and try
					// to execute our Step2.
					TestCriticalStall();
					TDoublePtr NewNext;
					NewNext.AdvanceCounterAndState(LocalNext, TABAInc);
					NewNext.SetPtr(Item);
					if (LocalTailP->DoubleNext.InterlockedCompareExchange(NewNext, LocalNext))
					{
						break;
					}
				}
			}
		}

		// Try to execute our Step2: advance the container's tail pointer to point to the new actual tail:
		// the Item we added as the next pointer of the previous tail.
		{
			TestCriticalStall();
			TDoublePtr NewTail;
			NewTail.AdvanceCounterAndState(LocalTail, TABAInc);
			NewTail.SetPtr(Item);
			Tail.InterlockedCompareExchange(NewTail, LocalTail);
		}
	}

	[[nodiscard]] T* Pop()
	{
		// Pop in a lock-free queue is complicated because it has to accomodate complexity in Push: it has to
		// accomodate the possibility of the tail pointer not pointing to the end of the list, see the comment in
		// Push().
		//
		// Before popping the head of the list, we have to restore the condition that the tail pointer points
		// to the end of the list (by executing Push's Step2), so that we don't allow the case that the tail
		// pointer points to the element we just popped off the head of the list.

		T* Result = nullptr;
		TDoublePtr LocalHead;
		while (true)
		{
			LocalHead.AtomicRead(Head);
			TDoublePtr LocalTail;
			LocalTail.AtomicRead(Tail);
			TDoublePtr LocalNext;
			LocalNext.AtomicRead(FLockFreeLinkPolicy::DerefLink(LocalHead.GetPtr())->DoubleNext);

			// As we do in Push, to improve performance during heavy contention, check whether Head has already been
			// modified by another thread while we were dereferencing memory in LocalHead->DoubleNext and if so, skip
			// the relatively expensive call to InterlockedCompareExchange that is then guaranteed to fail.
			TDoublePtr LocalHeadTest;
			LocalHeadTest.AtomicRead(Head);
			if (LocalHead == LocalHeadTest)
			{
				// Test whether we are in one of two possible states that prevent an immediate pop:
				// State1: The queue is empty
				// State2: The queue has one element in it but the tail pointer is out of date and is not
				//         pointing to the actual tail
				// These cases are identified by the Head and Tail pointers being identical.
				if (LocalHead.GetPtr() == LocalTail.GetPtr())
				{
					// Test whether the tail we read is "currently" up to date; if so the queue is "currently" empty.
					// The value of "currently" in this case is complicated, but it can be proven that we can exit
					// without popping because the queue was empty at some point in time after our function began.
					if (!LocalNext.GetPtr())
					{
						// The queue was empty at some point in our function, return a null value.
						return nullptr;
					}

					// We have been called in the middle of Step1 and Step2 from a Push on another thread. Go ahead and
					// try to complete the other thread's Step2 ourselves rather than waiting for that potentially
					// frozen other thread to do it.
					TestCriticalStall();
					TDoublePtr NewTail;
					NewTail.AdvanceCounterAndState(LocalTail, TABAInc);
					NewTail.SetPtr(LocalNext.GetPtr());
					Tail.InterlockedCompareExchange(NewTail, LocalTail);
				}
				else
				{
					// We thing the list is non-empty; the tail pointer is pointing to somewhere past the head pointer.
					// Try to remove the head pointer and return it.
					TestCriticalStall();
					Result = (T*)FLockFreeLinkPolicy::DerefLink(LocalNext.GetPtr())->Payload.load(std::memory_order_relaxed);
					TDoublePtr NewHead;
					NewHead.AdvanceCounterAndState(LocalHead, TABAInc);
					NewHead.SetPtr(LocalNext.GetPtr());
					if (Head.InterlockedCompareExchange(NewHead, LocalHead))
					{
						break;
					}
				}
			}
		}
		FLockFreeLinkPolicy::FreeLockFreeLink(LocalHead.GetPtr());
		return Result;
	}

	template <typename ContainerType>
	void PopAll(ContainerType& OutContainer)
	{
		while (T* Item = Pop())
		{
			OutContainer.Add(Item);
		}
	}


	[[nodiscard]] inline bool IsEmpty() const
	{
		TDoublePtr LocalHead;
		LocalHead.AtomicRead(Head);
		TDoublePtr LocalNext;
		LocalNext.AtomicRead(FLockFreeLinkPolicy::DerefLink(LocalHead.GetPtr())->DoubleNext);
		return !LocalNext.GetPtr();
	}

private:
	alignas(TPaddingForCacheContention) TDoublePtr Head;
	alignas(TPaddingForCacheContention) TDoublePtr Tail;
};

} // UE::LockFreeList::Private


/**
 * A multi-priority, threadsafe lockless QUEUE of tasks with built-in tracking of which worker threads are idle,
 * used to drive the task graph's worker threads.
 *
 * Payloads are held in FIFO queues, each of these queues is a FLockFreePointerFIFOBase that supports the
 * lockless QUEUE behavior. There is one of these queues for each priority in [0,NumPriorities).
 *
 * Push takes a priority, and Pop does not; Pop drains the highest priority first (Priority 0 is highest). 
 *
 * Unlike a normal queue, Push and Pop have extra responsibilities.
 * This class has a single atomic Pointer+Counter named MasterState whose "pointer" bits are not a pointer at all but
 * a bitmask: if bit N is set then worker thread N is currently idle waiting for work. The counter bits of MasterState
 * provide protection against ABA problems that would otherwise occur when locklessly setting the pointer bits.
 * 
 * Push's extra responsibility is to find an idle thread (if there is one) and mark it non-idle (find and mark are
 * executed atomically and locklessly), and then report that thread to the caller, which must then wake that thread to
 * pop and process the task that was just pushed.
 *
 * Pop's extra responsibility includes an extra argument - MyThread: Pop(MyThread, bAllowStall) returns the
 * highest-priority available task as is usual for a queue, but if the queues are empty and bAllowStall is true, it
 * it locklessly marks MyThread as stalled and returns nullptr, signaling the caller to sleep until a later
 * Push wakes it.
 * 
 * Push and Pop coordinate through atomic operations on MasterState to prevent the possibility of Pop putting
 * a thread to sleep while Push expects that thread to handle the new task.
 *
 * The number of worker threads is bounded by the bits available in the pointer field
 * (FLockFreeLinkPolicy::MAX_BITS_IN_TLinkPtr); Pop asserts MyThread is within that range.
 *
 * @tparam T                          The task payload type; this queue contains pointers to instances of T.
 *                                    Memory for those instances is owned by the caller, not this queue.
 * @tparam TPaddingForCacheContention Alignment applied to the FIFO sub-queues and MasterState so that their data is on
 *                                    separate cache lines, avoiding false sharing with neighboring data.
 * @tparam NumPriorities              Number of distinct priority levels (separate FIFO sub-queues), drained 0-first.
 */
template<class T, int TPaddingForCacheContention, int NumPriorities>
class FStallingTaskQueue
{
	UE_NONCOPYABLE(FStallingTaskQueue)

	typedef FLockFreeLinkPolicy::TDoublePtr TDoublePtr;
	typedef FLockFreeLinkPolicy::TLink TLink;
	typedef FLockFreeLinkPolicy::TLinkPtr TLinkPtr;
public:
	[[nodiscard]] FStallingTaskQueue()
	{
		MasterState.Init();
	}
	int32 Push(T* InPayload, uint32 Priority)
	{
		checkLockFreePointerList(Priority < NumPriorities);
		PriorityQueues[Priority].Push(InPayload);

		TDoublePtr LocalMasterState;
		TDoublePtr NewMasterState;
		int32 ThreadToWake;

		while (true)
		{
			LocalMasterState.AtomicRead(MasterState);
			NewMasterState.AdvanceCounterAndState(LocalMasterState, 1);
			ThreadToWake = FindThreadToWake(LocalMasterState.GetPtr());
			// Possible performance optimization: avoid starting the task thread if the queues are empty, which can
			// occur if another thread takes the task we just added before we successfully run
			// InterlockedCompareExchange. But that code would be complicated and the optimization is not very
			// important. Without the optimization, it is possible that we do a redundant wake-up, but for task
			// threads, that can happen anyway. For named threads, the rare redundant wakeup seems acceptable.
			if (ThreadToWake >= 0)
			{
				NewMasterState.SetPtr(TurnOffBit(LocalMasterState.GetPtr(), ThreadToWake));
			}
			else
			{
				NewMasterState.SetPtr(LocalMasterState.GetPtr());
			}

			if (MasterState.InterlockedCompareExchange(NewMasterState, LocalMasterState))
			{
				break;
			}
		}
		return ThreadToWake;
	}

	[[nodiscard]] T* Pop(int32 MyThread, bool bAllowStall)
	{
		check(MyThread >= 0 && MyThread < FLockFreeLinkPolicy::MAX_BITS_IN_TLinkPtr);

		while (true)
		{
			TDoublePtr LocalMasterState;
			LocalMasterState.AtomicRead(MasterState);
			// Assert MyThread is not stalled: you should not be stalled if you are asking for a task
			// Note: this assertion is commented out because it sometimes fails, we have not been able to determine why.
			// checkLockFreePointerList(!TestBit(LocalMasterState.GetPtr(), MyThread) || !FPlatformProcess::SupportsMultithreading());
			for (int32 Index = 0; Index < NumPriorities; Index++)
			{
				T *Result = PriorityQueues[Index].Pop();
				if (Result)
				{
					// Advance the ABA counter of MasterState without changing any of its ThreadIsStalled bits.
					while (true)
					{
						TDoublePtr NewMasterState;
						NewMasterState.AdvanceCounterAndState(LocalMasterState, 1);
						NewMasterState.SetPtr(LocalMasterState.GetPtr());
						if (MasterState.InterlockedCompareExchange(NewMasterState, LocalMasterState))
						{
							return Result;
						}
						LocalMasterState.AtomicRead(MasterState);
						// Assert MyThread is not stalled: you should not be stalled if you are asking for a task
						checkLockFreePointerList(!TestBit(LocalMasterState.GetPtr(), MyThread) || !FPlatformProcess::SupportsMultithreading());
					}
				}
			}
			if (!bAllowStall)
			{
				break; // if we aren't stalling, we are done, the queues are empty
			}
			{
				// Try to locklessly change MasterState's ThreadIsStalled bit for MyThread to true, using
				// InterlockedCompareExchange, along with advancing the counter bits of MasterState to prevent an
				// ABA problem.
				TDoublePtr NewMasterState;
				NewMasterState.AdvanceCounterAndState(LocalMasterState, 1);
				NewMasterState.SetPtr(TurnOnBit(LocalMasterState.GetPtr(), MyThread));
				if (MasterState.InterlockedCompareExchange(NewMasterState, LocalMasterState))
				{
					break;
				}
			}
		}
		return nullptr;
	}

private:

	[[nodiscard]] static int32 FindThreadToWake(TLinkPtr Ptr)
	{
		int32 Result = -1;
		UPTRINT Test = UPTRINT(Ptr);
		if (Test)
		{
			Result = 0;
			while (!(Test & 1))
			{
				Test >>= 1;
				Result++;
			}
		}
		return Result;
	}

	[[nodiscard]] static TLinkPtr TurnOffBit(TLinkPtr Ptr, int32 BitToTurnOff)
	{
		return (TLinkPtr)(UPTRINT(Ptr) & ~(UPTRINT(1) << BitToTurnOff));
	}

	[[nodiscard]] static TLinkPtr TurnOnBit(TLinkPtr Ptr, int32 BitToTurnOn)
	{
		return (TLinkPtr)(UPTRINT(Ptr) | (UPTRINT(1) << BitToTurnOn));
	}

	[[nodiscard]] static bool TestBit(TLinkPtr Ptr, int32 BitToTest)
	{
		return !!(UPTRINT(Ptr) & (UPTRINT(1) << BitToTest));
	}

	UE::LockFreeList::Private::FLockFreePointerFIFOBase<T, TPaddingForCacheContention> PriorityQueues[NumPriorities];
	// not a pointer to anything, rather tracks the stall state of all threads servicing this queue.
	alignas(TPaddingForCacheContention) TDoublePtr MasterState;
};


/**
 * Threadsafe lockless STACK container that stores pointers to instances of T and supports Push and Pop functions.
 * Push and Pop behave as Last-In-First-Out, also known as a Stack. Memory is not owned for the instances of T; the
 * caller is responsible for memory management.
 *
 * @tparam TPaddingForCacheContention Alignment applied to the container's data so it can sit on its own cache line,
 *                                    avoiding false sharing with neighboring data.
 */
template<class T, int TPaddingForCacheContention>
class TLockFreePointerListLIFOPad : private UE::LockFreeList::Private::FLockFreePointerListLIFOBase<T, TPaddingForCacheContention>
{
private:
	using Super = UE::LockFreeList::Private::FLockFreePointerListLIFOBase<T, TPaddingForCacheContention>;
public:

	/**
	 * Push an item onto the head of the container.
	 *
	 * @param NewItem, the new item to push on the container, cannot be NULL.
	 */
	void Push(T *NewItem)
	{
		Super::Push(NewItem);
	}

	/**
	 * Pop an item from the container or return NULL if the container is empty.
	 * @return The popped item, if any.
	 */
	[[nodiscard]] T* Pop()
	{
		return Super::Pop();
	}

	/**
	 * Pop all items from the container.
	 *
	 * @param Output The array to hold the returned items. Must be empty.
 	 */
	template <typename ContainerType>
	void PopAll(ContainerType& Output)
	{
		Super::PopAll(Output);
	}

	/**
	 * Pop all items from the container and call a functor for each of them.
	 */
	template <typename FunctorType>
	void PopAllAndApply(FunctorType InFunctor)
	{
		Super::PopAllAndApply(InFunctor);
	}

	/**
	 * Return whether the container empty.
	 *
	 * CAUTION: This method's safety depends on external assumptions. For example, if another thread could add to the
	 *          list at any time, the return value is no better than a best guess. Expected use is that the container
	 *          is not being access concurrently when this is called.
	 */
	[[nodiscard]] UE_FORCEINLINE_HINT bool IsEmpty() const
	{
		return Super::IsEmpty();
	}
};


/**
 * Threadsafe lockless STACK container that stores pointers to instances of T and supports Push and Pop functions.
 * Push and Pop behave as Last-In-First-Out, also known as a Stack. Memory is not owned for the instances of T; the
 * caller is responsible for memory management.
 */
template<class T>
class TLockFreePointerListLIFO : public TLockFreePointerListLIFOPad<T, 0>
{

};


/**
 * Threadsafe lockless container that stores pointers to instances of T and supports Push and Pop functions.
 * Push and Pop provide no order guarantee; currently they are a stack because this is most efficient, but that
 * ordering is not guaranteed and may change without deprecation. Memory is not owned for the instances of T;
 * the caller is responsible for memory management.
 */
template<class T, int TPaddingForCacheContention>
class TLockFreePointerListUnordered : public TLockFreePointerListLIFOPad<T, TPaddingForCacheContention>
{

};


/**
 * Threadsafe lockless QUEUE container that stores pointers to instances of T and supports Push and Pop functions.
 * Push and Pop behave as First-In-First-Out, also known as a Queue. Memory is not owned for the instances of T; the
 * caller is responsible for memory management.
 *
 * @tparam TPaddingForCacheContention Alignment applied to the container's data so it can sit on its own cache line,
 *                                    avoiding false sharing with neighboring data.
 */
template<class T, int TPaddingForCacheContention>
class TLockFreePointerListFIFO : private UE::LockFreeList::Private::FLockFreePointerFIFOBase<T, TPaddingForCacheContention>
{
private:
	using Super = UE::LockFreeList::Private::FLockFreePointerFIFOBase<T, TPaddingForCacheContention>;

public:

	/**
	 * Push an item onto the head of the container.
	 *
	 * @param NewItem, the new item to push on the container, cannot be NULL.
	 */
	void Push(T *NewItem)
	{
		Super::Push(NewItem);
	}

	/**
	 * Pop an item from the container or return NULL if the container is empty.
	 *
	 * @return The popped item, if any.
	 */
	[[nodiscard]] T* Pop()
	{
		return Super::Pop();
	}

	/**
	 * Pop all items from the container.
	 *
	 * @param Output The array to hold the returned items. Must be empty.
	 */
	template <typename ContainerType>
	void PopAll(ContainerType& Output)
	{
		Super::PopAll(Output);
	}

	/**
	 *	Return whether the container is empty.
	 *
	 * CAUTION: This method's safety depends on external assumptions. For example, if another thread could add to the
	 *          list at any time, the return value is no better than a best guess. Expected use is that the container
	 *          is not being access concurrently when this is called.
	 */
	[[nodiscard]] UE_FORCEINLINE_HINT bool IsEmpty() const
	{
		return Super::IsEmpty();
	}
};


/**
 * Threadsafe lockless container that stores pointers to instances of T and supports Push and Pop functions. It also
 * supports an atomic Close state settable from the single consumer of the Pop function that prevents any further
 * Pushing from producers.
 * 
 * Push and Pop provide no order guarantee; currently they are a stack because this is most efficient, but that
 * ordering is not guaranteed and may change without deprecation. Memory is not owned for the instances of T;
 * the caller is responsible for memory management.
 * 
 * @tparam TPaddingForCacheContention Alignment applied to the container's data so it can sit on its own cache line,
 *                                    avoiding false sharing with neighboring data.
 */
template<class T, int TPaddingForCacheContention>
class TClosableLockFreePointerListUnorderedSingleConsumer : private UE::LockFreeList::Private::FLockFreePointerListLIFOBase<T, TPaddingForCacheContention, 2>
{
private:
	using Super = UE::LockFreeList::Private::FLockFreePointerListLIFOBase<T, TPaddingForCacheContention, 2>;

public:
	/**
	 * Reset the list to the initial state. Not thread safe, but used for recycling when we know all users are gone.
	 */
	void Reset()
	{
		Super::Reset();
	}

	/**
	 * Push an item onto the head of the list, unless the list is closed
	 *
	 * @param NewItem, the new item to push on the list, cannot be NULL
	 * @return true if the item was pushed on the list, false if the list was closed.
	 */
	bool PushIfNotClosed(T *NewItem)
	{
		return Super::PushIf(NewItem, [](uint64 State)->bool {return !(State & 1); });
	}

	/**
	 * Pop all items from the list and atomically close it.
	 *
	 * @param Output The array to hold the returned items. Must be empty.
	 */
	template <typename ContainerType>
	void PopAllAndClose(ContainerType& Output)
	{
		auto CheckOpenAndClose = [](uint64 State) -> uint64
		{
			checkLockFreePointerList(!(State & 1));
			return State | 1;
		};
		Super::PopAllAndChangeState(Output, CheckOpenAndClose);
	}

	/**
	 * Check if the list is closed
	 *
	 * @return true if the list is closed.
	 */
	[[nodiscard]] bool IsClosed() const
	{
		return !!(Super::GetState() & 1);
	}
};


/**
 * Threadsafe usually-lockless STACK container that stores non-null pointers to instances of T and supports Push and
 * Pop functions. Push and Pop behave as Last-In-First-Out, also known as a Stack. Memory is not owned for the
 * instances of T; the caller is responsible for their memory management.
 *
 * Usually-lockless means that all but a small fraction of Push and Pop operations are effectively lockless. Every
 * operations takes a shared lock, so in that sense they are not strictly lockless, but since the lock is shared they
 * are not blocked. Further, some operations enter a unique lock, blocking all other threads until done. This occurs
 * in two cases:
 *
 *     1. Push finds that the container has run out of link nodes and needs to allocate more.
 *     2. Many pairs of Push/Pop operations have executed, so that the counters used to prevent ABA problems overflow
 *         and we need to reset the counters, and need to guarantee that no threads are in the middle of a lockless
 *         operation. Counters are exhausted after N*Alignment pop operations. Current alignment is 16. N is the
 *         number of allocated-but-unused link nodes. To ensure this lock occurs infrequently, the class keeps
 *         N > BatchCountDefault (constructor argument, defaults to 128), so 16*128 == 2K pops can occur before the
 *         lock.
 *
 * This class also supports callers that need to not use the Allocator at all for a given warmup period. The template
 * argument InitialElementCount specifies inline memory for the first batch of LinkNodes; Allocator is not called until
 * this initial buffer is exhausted.
 *
 * @tparam AllocatorType Allocator that provides Malloc and Free function for the stack's internal memory; the
 *         container has an instance of this type.
 * @tparam InitialElementCount Number of Push operations to support from inline memory before Allocator needs to be
 *                             used.
 * @tparam TPaddingForCacheContention Alignment applied to the Link nodes so that each node can sit on its own
 *                                    cache line, avoiding false sharing with neighboring data. A large alignment makes
 *                                    this class memory-expensive; the size of LinkNodes without padding is 16 bytes,
 *                                    setting TPaddingForCacheContention to e.g. 128 would add an additional 7*16 bytes
 *                                    per element.
 */
template<class T,
	typename AllocatorType = UE::LockFreeList::FMemoryWrapper,
	uint32 InitialElementCount = 0,
	uint32 TPaddingForCacheContention = 0>
class TDynamicLockFreePointerListLIFO
{
public:
	static constexpr uint32 BatchCountDefault = 128;

	using FPointerWithABACounterLowBits = UE::LockFreeList::Private::FPointerWithABACounterLowBits;

	/**
	 * Construct with the given BatchCount and Allocator.
	 *
	 * BatchCount specifies both how many link nodes to allocate in a single allocation and how many link nodes
	 * must remain unused to reduce the occurrence of UniqueLocks during pairs of repeated Push/Pop operations.
	 * Batchcount of 0 uses the BatchCountDefault.
	 *
	 * Allocator is a type that must support (static or instance) functions Malloc and Free; see FMemory for
	 * the function prototypes of Malloc and Free.
	 */
	TDynamicLockFreePointerListLIFO(uint32 InBatchCount = 0, AllocatorType&& InAllocator = AllocatorType());
	~TDynamicLockFreePointerListLIFO();

	/** Push a non-null pointer onto the head of the stack. */
	void Push(T* NewItem);
	/** Pop an item from the stack or return nullptr if the stack is empty. */
	[[nodiscard]] T* Pop();

private:
	static constexpr uint32 LinkNodeAlignment =
		TPaddingForCacheContention > (uint32)FPointerWithABACounterLowBits::RequiredAlignment ?
		TPaddingForCacheContention : (uint32)FPointerWithABACounterLowBits::RequiredAlignment;
	/**
	 * The structure of nodes in stack's linked list implementation. Has a copy of the user's payload pointer as well
	 * as the separate data required for the stack's implementation.
	 */
	struct alignas(LinkNodeAlignment) FLinkNode
	{
		/**
		 * The user's pointer that they are storing within our container. Note that this field has to be an atomic,
		 * even though we only access it from one thread at a time, because we need a memory fence on it in between
		 * one thread pushing it in and another thread popping it out.
		 */
		std::atomic<void*> Payload;

		/**
		 * When stored in one of the linked lists in this class, this is the pointer to the next element in the list.
		 * We use InterlockedCompareExchange while loops to implement lockless stack Push and Pop operations. To prevent
		 * ABA problems, we need the pointers we are modifying with InterlockedCompareExchange to have ABA counters on
		 * them. The variant of ABA counter we use is that every LinkNode carries its own counter with it, and its
		 * referencer stores that counter in the pointer to the LinkNode. There is always only a single non-stale
		 * pointer to a given linknode at any time snapshot, so storing the data on that single pointer still keeps only
		 * a single counter that is paired with the linknode itself.
		 */
		FPointerWithABACounterLowBits Next;
	};

	/**
	 * Template struct holder of c-style array of FLinkNode. We need this to be templated so that we can support
	 * a zero-length-array version of it; 0-length-arrays are not directly supported in c++.
	 */
	template <uint32 Length>
	struct FLinkNodeStaticArray
	{
		FLinkNode Elements[Length];
		FLinkNode* GetElements()
		{
			return Elements;
		}
	};

	/** Specialization of FLinkNodeStaticArray for the zero-length case; it elides the array declaration. */
	template <>
	struct FLinkNodeStaticArray<0>
	{
		FLinkNode* GetElements()
		{
			return nullptr;
		}
	};

private:
	/** Push a user-provided void* onto the UserStack, using the provided LinkNode ptr for storage. */
	void PushUserNodeWithinSharedLock(void* NewItem, const FPointerWithABACounterLowBits& NewHeadPtr);
	/**
	 * Pop a LinkNode carrying a user-provided void* from the UserStack and return true, or return false if UserStack
	 * is empty.
	 */
	bool PopUserNodeWithinSharedLock(FPointerWithABACounterLowBits& OutLinkNodePtr);
	/** Pop an empty LinkNode from the LinkNodePool and return true, or return false if LinkNodePool is empty. */
	bool ClaimLinkNodeWithinSharedLock(FPointerWithABACounterLowBits& OutLinkNodePtr);
	/** Push an empty LinkNode into one of the LinkNode pools, either LinkNodePool or ExhaustedLinkNodePool. */
	void ReleaseLinkNodeWithinSharedLock(const FPointerWithABACounterLowBits& NewHeadPtr,
		FPointerWithABACounterLowBits& TargetPool);
	/**
	 * Pop a LinkNode from the front of a linked-list chain of LinkNodes. Caller provides a reference to the head pointer
	 * of the list chain to pop from. This function is lockless, and uses counter bits in the FPointerWithABACounterLowBits
	 * pointers to prevent ABA problems. Return true if successful, or false if head pointer is null when read.
	 */
	bool PopLinkNodeWithinSharedLock(FPointerWithABACounterLowBits& OutLinkNodePtr,
		FPointerWithABACounterLowBits& TargetPool);
	/**
	 * Push a LinkNode onto the front of a linked-list chain of LinkNodes. Caller provides a reference to the head pointer
	 * of the list chain to push to. This function is lockless, and uses counter bits in the FPointerWithABACounterLowBits
	 * pointers to prevent ABA problems.
	 */
	void PushLinkNodeWithinSharedLock(const FPointerWithABACounterLowBits& NewHeadPtr,
		FPointerWithABACounterLowBits& TargetPool);
	/**
	 * Called when no more LinkNodes are available in LinkNodePool. Attempts to refill from ExhaustedLinkNodePool, and
	 * if count is still insufficient, allocates a new batch from Allocator.
	 */
	void AllocateLinkNodeBatchWithinUniqueLock();
	/**
	 * Called from destructor, frees all allocated memory. Assumes that all other pointers to the LinkNodes are
	 * cleared by the caller or are becoming unreferenced due to class destructor.
	 */
	void DestructAllocationBatchesWithinUniqueLock();
	/** Pushes the LinkNode pointers from the inline-provided buffer into the LinkNodePool. */
	void AllocateInitialBatchWithinConstructor();

private:
	/**
	 * The optionally-sized (including possibly zero-sized) array of initial FLinkNodes, to avoid calling
	 * Allocate until the buffer is used up. This is useful for use during c++-Pre-Main queues.
	 */
	FLinkNodeStaticArray<InitialElementCount> InitialBatch;
	/**
	 * The dynamic allocations of LinkNodes this class has made. This is a linked list of allocations. Each
	 * element of the linked list is the first element in an array of FLinkNodes that was allocated in a single
	 * Malloc call.
	 */
	FLinkNode* AllocationBatches = nullptr;
	/** LinkNodes that have been allocated for use in UserStack but that are not currently used in it. */
	FPointerWithABACounterLowBits LinkNodePool;
	/**
	 * LinkNodes that have been allocated for use in UserStack but that are not currently used in it. Further,
	 * these are LinkNodes that have exhausted all values of their ABA counter, and cannot be stored again in
	 * LinkNodePool or UserStack until we lock out all threads by entering an exclusive lock.
	 */
	FPointerWithABACounterLowBits ExhaustedLinkNodePool;
	/** A linked-list of LinkNodes that contains the Payloads that have been pushed into this container by users. */
	FPointerWithABACounterLowBits UserStack;
	/**
	 * The number of elements in ExhaustedLinkNodePool, used to quickly decide whether we need to allocate more
	 * linkNodes when LinkNodePool becomes empty.
	 */
	std::atomic<uint32> ExhaustedCount{ 0 };
	/**
	 * The Read/Write Lock. Most public operations occur locklessly while holding the read lock. When we run out
	 * of or exhaust allocated LinkNodes, we take the write lock.
	 */
	UE::FPlatformSharedMutex Lock;
	/** Instance of AllocatorType that provides our Malloc and Free calls. */
	AllocatorType Allocator;
	/**
	 * Read-only data set in constructor that specifies two related sizes: How many FLinkNodes to allocate in a single
	 * call to Malloc, and how many linknodes mut be allocated and unused in LinkNodePool after a call to Allocate.
	 */
	const uint32 BatchCount = BatchCountDefault;
};

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
TDynamicLockFreePointerListLIFO(uint32 InBatchCount, AllocatorType&& InAllocator)
	: Allocator(MoveTemp(InAllocator))
	, BatchCount(InBatchCount >= 2 ? InBatchCount : BatchCountDefault)
{
	AllocateInitialBatchWithinConstructor();
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
~TDynamicLockFreePointerListLIFO()
{
	UE::TUniqueLock UniqueScopeLock(Lock);
	DestructAllocationBatchesWithinUniqueLock();
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
void TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
Push(T* NewItem)
{
	if (!ensureMsgf(NewItem != nullptr, TEXT("nullptr is invalid for TDynamicLockFreePointerListLIFO::Push")))
	{
		return;
	}

	{
		UE::TSharedLock SharedScopeLock(Lock);
		FPointerWithABACounterLowBits LinkNodePtr;
		if (ClaimLinkNodeWithinSharedLock(LinkNodePtr))
		{
			PushUserNodeWithinSharedLock(NewItem, LinkNodePtr);
			return;
		}
	}
	{
		UE::TUniqueLock UniqueScopeLock(Lock);
		FPointerWithABACounterLowBits LinkNodePtr;
		if (ClaimLinkNodeWithinSharedLock(LinkNodePtr))
		{
			PushUserNodeWithinSharedLock(NewItem, LinkNodePtr);
			return;
		}
		AllocateLinkNodeBatchWithinUniqueLock();
		if (ClaimLinkNodeWithinSharedLock(LinkNodePtr))
		{
			PushUserNodeWithinSharedLock(NewItem, LinkNodePtr);
			return;
		}
	}
	// Claim after Allocate within the critical section is logically guaranteed to succeed, except in cases
	// of out of memory. We fatal assert on out of memory, so we should always succeed.
	checkLockFreePointerList(false);
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
T* TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
Pop()
{
	UE::TSharedLock SharedScopeLock(Lock);
	FPointerWithABACounterLowBits PoppedLinkNode;
	if (!PopUserNodeWithinSharedLock(PoppedLinkNode))
	{
		return nullptr;
	}
	FLinkNode* LinkNode = reinterpret_cast<FLinkNode*>(PoppedLinkNode.GetPtr());
	checkLockFreePointerList(LinkNode != nullptr);
	T* OutPayload = reinterpret_cast<T*>(LinkNode->Payload.load(std::memory_order_relaxed));
	LinkNode->Payload.store(nullptr, std::memory_order_relaxed);

	// Pop is the point where we increment the counter to guarantee the counter is always bumped before a LinkNode
	// returns to LinkNodePool and UserStack. If we are out of room in the counter, then we have to push it onto
	// the ExhaustedLinkPool instead.
	uint64 OldCounter = PoppedLinkNode.IncrementCounter();
	if (OldCounter < FPointerWithABACounterLowBits::MaxCounterValue)
	{
		ReleaseLinkNodeWithinSharedLock(PoppedLinkNode, LinkNodePool);
	}
	else
	{
		ReleaseLinkNodeWithinSharedLock(PoppedLinkNode, ExhaustedLinkNodePool);
		uint32 OldValue = ExhaustedCount.fetch_add(1, std::memory_order_relaxed);
		// Check for integer overflow in the number of nodes in the ExhaustedLinkNodePool
		checkLockFreePointerList(OldValue < MAX_uint32);
	}
	return OutPayload;
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
void TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
PushUserNodeWithinSharedLock(void* NewItem, const FPointerWithABACounterLowBits& NewHeadPtr)
{
	// Set the payload
	FLinkNode* NewHead = reinterpret_cast<FLinkNode*>(NewHeadPtr.GetPtr());
	checkLockFreePointerList(NewHead != nullptr);
	NewHead->Payload.store(NewItem, std::memory_order_relaxed);

	// Chain the node into UserStack
	PushLinkNodeWithinSharedLock(NewHeadPtr, UserStack);
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
bool TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
PopUserNodeWithinSharedLock(FPointerWithABACounterLowBits& OutLinkNodePtr)
{
	return PopLinkNodeWithinSharedLock(OutLinkNodePtr, UserStack);
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
bool TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
ClaimLinkNodeWithinSharedLock(FPointerWithABACounterLowBits& OutLinkNodePtr)
{
	return PopLinkNodeWithinSharedLock(OutLinkNodePtr, LinkNodePool);
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
void TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
ReleaseLinkNodeWithinSharedLock(const FPointerWithABACounterLowBits& NewHeadPtr, FPointerWithABACounterLowBits& TargetPool)
{
	PushLinkNodeWithinSharedLock(NewHeadPtr, TargetPool);
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
bool TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
PopLinkNodeWithinSharedLock(FPointerWithABACounterLowBits& OutLinkNodePtr, FPointerWithABACounterLowBits& TargetPool)
{
	FLinkNode* OutLinkNode;
	for (;;)
	{
		OutLinkNodePtr.SetAll(TargetPool);
		OutLinkNode = reinterpret_cast<FLinkNode*>(OutLinkNodePtr.GetPtr());
		if (!OutLinkNode)
		{
			return false;
		}
		FPointerWithABACounterLowBits NewHead;
		NewHead.SetAll(OutLinkNode->Next);

		if (TargetPool.InterlockedCompareExchange(NewHead, OutLinkNodePtr))
		{
			break;
		}
	}
	OutLinkNode->Next.ResetAll();
	return true;
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
void TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
PushLinkNodeWithinSharedLock(const FPointerWithABACounterLowBits& NewHeadPtr, FPointerWithABACounterLowBits& TargetPool)
{
	FLinkNode* NewHead = reinterpret_cast<FLinkNode*>(NewHeadPtr.GetPtr());
	checkLockFreePointerList(NewHead != nullptr);

	for (;;)
	{
		FPointerWithABACounterLowBits OldHead;
		OldHead.SetAll(TargetPool);

		NewHead->Next.SetAll(OldHead);
		if (TargetPool.InterlockedCompareExchange(NewHeadPtr, OldHead))
		{
			break;
		}
	}
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
void TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
AllocateLinkNodeBatchWithinUniqueLock()
{
	// First move all elements on the ExhaustedLinkNodePool into LinkNodePool, and clear the Exhausted count.
	// If the count in LinkNodePool is now high enough for the threshold we require for good read performance, then
	// we do not need a new allocation. If it is not, then we additionally need to allocate a new batch and push
	// the new batch into LinkNodePool. 

	// We hold UniqueLock and LinkNodePool and ExhaustedLinkNodePool are only accessed within Lock so we do not
	// need interlocks.

	uint32 FreePoolSizeCount = 0;
	FLinkNode* LinkNodePoolTail = reinterpret_cast<FLinkNode*>(LinkNodePool.GetPtr());
	if (LinkNodePoolTail)
	{
		// This is a rare case; Allocate is usually only called when LinkNodePool is empty. We need to get a count
		// of elements in the LinkNodePool, and we need to get the tail pointer to chain the ExhaustedLinkPool into.
		// The downside to this operation is that we have to hold the UniqueLock for an extended duration while we
		// traverse the LinkNodePool.
		++FreePoolSizeCount;
		FLinkNode* Next = reinterpret_cast<FLinkNode*>(LinkNodePoolTail->Next.GetPtr());
		while (Next)
		{
			LinkNodePoolTail = Next;
			Next = reinterpret_cast<FLinkNode*>(LinkNodePoolTail->Next.GetPtr());
			++FreePoolSizeCount;
		}
	}

	if (ExhaustedLinkNodePool.GetPtr())
	{
		// Chain the ExhaustedLinkPool into the LinkPool. All of the counters are already reset to 0; this
		// was done when their pointers were pushed into the ExhaustedLinkPool. The important thing about this
		// operation is that we are doing it inside the UniqueLock, so there cannot be any other threads that are
		// in the middle of an InterlockedCompareExchange operation on one of the pointers in the pool, so we can
		// not have an ABA problem despite the fact that we are returning LinkNode pointers with earlier-seen
		// values to the LinkNodePool.
		if (!LinkNodePoolTail)
		{
			LinkNodePool.SetAll(ExhaustedLinkNodePool);
		}
		else
		{
			LinkNodePoolTail->Next.SetAll(ExhaustedLinkNodePool);
		}

		FreePoolSizeCount += ExhaustedCount.load(std::memory_order_relaxed);
		ExhaustedLinkNodePool.ResetAll();
		ExhaustedCount.store(0, std::memory_order_relaxed);
	}
	if (FreePoolSizeCount >= BatchCount)
	{
		// We have enough elements in LinkPool for good performance already, no need for a new allocation.
		return;
	}

	// Allocate a new batch.

	checkLockFreePointerList(BatchCount > 0);
	// Allocate one extra node to use as an element in our AllocationBatches linked list.
	uint32 AllocationNum = BatchCount + 1;
	FLinkNode* BatchPtr = reinterpret_cast<FLinkNode*>(
		Allocator.Malloc(sizeof(FLinkNode) * AllocationNum, alignof(FLinkNode)));
	TArrayView<FLinkNode> Batch(BatchPtr, AllocationNum);

	// Construct Batch[0] and link it into AllocationBatches to represent the new batch.
	// We hold UniqueLock and AllocationBatches is only accessed within Lock so we do not need interlocks.
	new (&Batch[0]) FLinkNode();
	Batch[0].Next.SetAll(reinterpret_cast<uint64>(AllocationBatches), 0);
	AllocationBatches = &Batch[0];

	// Construct each remaining element of the batch and assign them all into LinkNodePool.
	// We hold UniqueLock and LinkNodePool is only accessed within Lock so we do not need interlocks.
	for (FLinkNode& Element : Batch.RightChop(1))
	{
		new (&Element) FLinkNode();
		Element.Next.SetAll(LinkNodePool);
		LinkNodePool.SetAll(reinterpret_cast<uint64>(&Element), 0);
	}
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
void TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
DestructAllocationBatchesWithinUniqueLock()
{
	while (AllocationBatches)
	{
		FLinkNode* OldHead = AllocationBatches;
		AllocationBatches = reinterpret_cast<FLinkNode*>(OldHead->Next.GetPtr());
		Allocator.Free(OldHead);
	}
}

template<class T, typename AllocatorType, uint32 InitialElementCount, uint32 TPaddingForCacheContention>
void TDynamicLockFreePointerListLIFO<T, AllocatorType, InitialElementCount, TPaddingForCacheContention>::
AllocateInitialBatchWithinConstructor()
{
	if constexpr (InitialElementCount > 0)
	{
		TArrayView<FLinkNode> Batch(InitialBatch.GetElements(), InitialElementCount);

		// InitialBatch elements were constructed by pre-manual-constructor c++ constructor, so we
		// do not need to construct them. Assign them all into LinkNodePool.
		// We are in the constructor and not yet shared so we do not need interlocks.
		for (FLinkNode& Element : Batch)
		{
			Element.Next.SetAll(LinkNodePool);
			LinkNodePool.SetAll(reinterpret_cast<uint64>(&Element), 0);
		}
	}
}