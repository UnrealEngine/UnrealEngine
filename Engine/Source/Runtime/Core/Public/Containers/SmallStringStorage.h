// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/IntrusiveUnsetOptionalState.h"
#include "Misc/ReverseIterate.h"
#include "Templates/UnrealTemplate.h"
#include "Containers/AllowShrinking.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Array.h" // for TIndexedContainerIterator

namespace UE::Core::Private
{

/**
 * TSmallStringStorage - a TArray<CharType>-compatible character buffer with a Small String Optimization (SSO).
 *
 * It is designed as a drop-in replacement for the `TArray<ElementType, TSizedDefaultAllocator<32>>`
 * member that backs FString / FUtf8String / FAnsiString.  It exposes the subset of the TArray
 * interface that the string classes (and external code reaching through GetCharArray()) rely upon,
 * so that swapping the string's internal DataType requires no behavioural change in the string code.
 *
 * The object is exactly InInlineBytes bytes (the inline buffer size; 16 by default) and is a union of:
 *     - FHeapRep { ElementType* Data; int32 ArrayNum; int32 ArrayMax; }  (16 bytes, used when "large")
 *     - ElementType Small[InInlineBytes / sizeof(ElementType)]           (inline buffer, used when "small")
 *     - uint8       Bytes[InInlineBytes]                                 (raw access to the category byte)
 *
 *   The last byte, Bytes[kFlagByte], encodes the category in its top two bits:
 *     - 0b00xxxxxx : small.  The remaining six bits hold (kMaxSmallNum - Num), i.e. how many more
 *                    elements may be pushed before spilling.  When that value reaches 0 the byte is the
 *                    high byte of the maximally-full buffer's trailing element - which is the null
 *                    terminator (0), so the count byte and the terminator coincide.
 *     - 0b10xxxxxx : heap.   The FHeapRep is active; the flag is either a free tail byte (when the inline
 *                    buffer is larger than FHeapRep, e.g. 24 bytes) or ArrayMax's top two bits (when they
 *                    are the same size, e.g. 16-byte storage - see kFlagAliasesHeapMax).
 *     - 0b11xxxxxx : the intrusive TOptional 'unset' (tombstone) state.
 *
 *   "Num" here is the *presented* element count, matching TArray semantics where the string stores its
 *   null terminator as a real trailing element: an empty string has Num()==0, "abc" has Num()==4.
 *
 * Trivial relocatability:
 *   Small mode stores no pointer into itself (GetData() resolves &Small from `this`), so the whole
 *   object is bitwise-relocatable (memcpy + abandon source) just like TArray. This preserves UE's
 *   engine-wide assumption that the owning string type is trivially relocatable. Note however that,
 *   unlike a heap-backed string, *Str / GetData() are invalidated when a *small* string is moved or
 *   relocated - callers must not cache the pointer across such operations.
 */
template <typename InElementType, int32 InInlineBytes = 16, typename InAllocatorType = TSizedDefaultAllocator<32>>
class TSmallStringStorage
{
public:
	using ElementType = InElementType;
	using SizeType    = int32;

	// The heap-allocator type the owning string uses; also the allocator of the array MoveToArray() returns.
	// Required by TIndexedContainerIterator to query the default EAllowShrinking behaviour.
	using AllocatorType = InAllocatorType;

private:
	struct FHeapRep
	{
		ElementType* Data;
		SizeType     ArrayNum; // presented element count (includes the string's null terminator)
		SizeType     ArrayMax; // presented capacity
	};

	static constexpr int32 InlineBytes   = InInlineBytes;
	static constexpr int32 SmallCapacity = InlineBytes / (int32)sizeof(ElementType); // presented elements held inline
	static constexpr int32 MaxSmallNum   = SmallCapacity;   // max presented Num held inline (=> MaxSmallNum-1 user chars + null)
	static constexpr int32 FlagByte      = InlineBytes - 1; // index of the category / remaining-capacity byte
	static constexpr uint8 CategoryMask  = 0xC0;
	static constexpr uint8 HeapFlag      = 0x80;
	static constexpr uint8 Tombstone     = 0xC0;

	static_assert(InlineBytes % (int32)sizeof(ElementType) == 0, "The inline buffer size must be a whole multiple of the element size.");
	static_assert(SmallCapacity >= 1 && MaxSmallNum < 64, "The inline buffer must hold at least one element and at most 63 (the count must fit in 6 bits).");
	static_assert(InlineBytes >= (int32)sizeof(FHeapRep), "The inline buffer must be at least as large as the heap representation.");

	// When the inline buffer is exactly the size of FHeapRep (e.g. 16-byte storage), the flag byte at [FlagByte] is the most-significant byte of the heap capacity (ArrayMax).
	// The category then lives in ArrayMax's top two bits and capacity is masked to the low 30 bits (~1 GiB of elements).
	// With a larger inline buffer (e.g. 24 bytes) the flag byte sits past FHeapRep, so ArrayMax keeps its full range.
	static constexpr bool   FlagAliasesHeapMax = (InlineBytes == (int32)sizeof(FHeapRep));
	static constexpr uint32 HeapMaxFlagBits    = 0x80000000u; // category 0b10 in ArrayMax's top two bits
	static constexpr uint32 HeapMaxCapMask     = FlagAliasesHeapMax ? 0x3FFFFFFFu : 0xFFFFFFFFu; // capacity == ArrayMax's low 30 bits

	using USizeType = std::make_unsigned_t<SizeType>;
	// Largest element count the capacity field can represent. When the inline buffer aliases ArrayMax the top two bits hold the category flag, so capacity is limited to 30 bits (~1 GiB of elements);
	static constexpr SizeType MaxAllocatableNum = (SizeType)(FlagAliasesHeapMax ? HeapMaxCapMask : 0x7FFFFFFFu);

	union
	{
		FHeapRep    Heap;
		ElementType Small[SmallCapacity];
		uint8       Bytes[InlineBytes];
	};

	FORCEINLINE bool IsSmall() const
	{
		return (Bytes[FlagByte] & CategoryMask) == 0;
	}

	FORCEINLINE bool IsHeap() const
	{
		return (Bytes[FlagByte] & CategoryMask) == HeapFlag;
	}

	FORCEINLINE SizeType SmallNum() const
	{
		return MaxSmallNum - (SizeType)Bytes[FlagByte];
	}

	FORCEINLINE void SetSmallNum(SizeType Number)
	{
		Bytes[FlagByte] = (uint8)(MaxSmallNum - Number);
	}

	// Heap capacity, with the category bits masked off when they share ArrayMax's top byte.
	FORCEINLINE SizeType HeapMax() const
	{
		return (SizeType)((uint32)Heap.ArrayMax & HeapMaxCapMask);
	}

	FORCEINLINE SizeType Max() const
	{
		return IsSmall() ? MaxSmallNum : HeapMax();
	}

	// Store the heap capacity and (re)mark the object as heap-allocated. Use this instead of writing
	// Heap.ArrayMax directly, so the category flag is preserved whether it lives in a free tail byte or in ArrayMax's top two bits.
	FORCEINLINE void SetHeapCapacityAndFlag(SizeType Capacity)
	{
		if constexpr (FlagAliasesHeapMax)
		{
			check(Capacity <= MaxAllocatableNum);	// Capacity is too big and our bit flags will corrupt it
			Heap.ArrayMax = (SizeType)((uint32)Capacity | HeapMaxFlagBits);
		}
		else
		{
			Heap.ArrayMax   = Capacity;
			Bytes[FlagByte] = HeapFlag;
		}
	}

	static FORCEINLINE ElementType* AllocateBytes(SizeType Capacity)
	{
		return (ElementType*)FMemory::Malloc((SIZE_T)Capacity * sizeof(ElementType));
	}

	static FORCEINLINE SizeType QuantizeReserveCapacity(SizeType RequiredNum)
	{
		checkSlow(RequiredNum > 0);
		const SizeType Quantized = ::DefaultCalculateSlackReserve<SizeType>(RequiredNum, sizeof(ElementType), /*bAllowQuantize*/ true);
		return Quantized <= MaxAllocatableNum ? Quantized : MaxAllocatableNum;
	}

	static FORCEINLINE void CopyInlineBytes(void* Dest, const void* Src)
	{
		// this is just one load\store for 16 bytes of inline data
		struct FInlineBlock
		{
			uint8 Raw[InlineBytes];
		};
		*static_cast<FInlineBlock*>(Dest) = *static_cast<const FInlineBlock*>(Src);
	}

	void SetNumUnchecked(SizeType NewNum)
	{
		// Capacity must already be ensured by the caller.
		if (IsSmall())
		{
			SetSmallNum(NewNum);
		}
		else
		{
			Heap.ArrayNum = NewNum;
		}
	}

	FORCEINLINE void FreeIfHeap()
	{
		if (IsHeap())
		{
			FMemory::Free(Heap.Data);
		}
	}

	/**
	 * Ensure storage can hold at least RequiredNum presented elements, preserving the current contents.
	 * The common "already fits" case is a tiny inlined check; the allocation work lives out-of-line in GrowSlow() so it isn't duplicated into every append/insert call site
	 */
	UE_REWRITE void GrowTo(SizeType RequiredNum, bool bAllowSlack)
	{
		checkSlow(RequiredNum >= 0);
		if ((USizeType)RequiredNum > (USizeType)Max())
		{
			GrowSlow(RequiredNum, bAllowSlack);
		}
	}

	FORCENOINLINE void GrowSlow(SizeType RequiredNum, bool bAllowSlack)
	{
		if ((USizeType)RequiredNum > (USizeType)MaxAllocatableNum)
		{
			UE::Core::Private::OnInvalidArrayNum((unsigned long long)(USizeType)RequiredNum);
		}

		// Set it to 0 for strings that stored inline to prevent excessive growth
		const SizeType CurrentHeapMax = IsSmall() ? 0 : HeapMax();

		SizeType NewMax = bAllowSlack
			? ::DefaultCalculateSlackGrow<SizeType>(RequiredNum, CurrentHeapMax, sizeof(ElementType), /*bAllowQuantize*/ true)
			: ::DefaultCalculateSlackReserve<SizeType>(RequiredNum, sizeof(ElementType), /*bAllowQuantize*/ true);

		// The slack/quantization growth above can overshoot the capacity field; clamp it back
		if (NewMax > MaxAllocatableNum)
		{
			NewMax = MaxAllocatableNum;
		}

		if (IsSmall())
		{
			const SizeType CurNum = SmallNum();
			ElementType* NewPtr = AllocateBytes(NewMax);
			CopyInlineBytes(NewPtr, Small);	// copy regardless, even if CurNum is 0

			Heap.Data     = NewPtr;
			Heap.ArrayNum = CurNum;
			SetHeapCapacityAndFlag(NewMax);
		}
		else
		{
			Heap.Data = (ElementType*)FMemory::Realloc(Heap.Data, (SIZE_T)NewMax * sizeof(ElementType));
			SetHeapCapacityAndFlag(NewMax);
		}
	}

	/** If currently on the heap but small enough to fit inline, move the data back into the inline buffer. */
	void ConditionalShrinkToInline()
	{
		if (IsHeap() && Heap.ArrayNum <= MaxSmallNum)
		{
			ElementType*   OldPtr = Heap.Data;
			const SizeType Num    = Heap.ArrayNum;

			CopyInlineBytes(Small, OldPtr);
			SetSmallNum(Num);
			FMemory::Free(OldPtr);
		}
	}

	//
	// Construction helpers (assume *this is raw, uninitialized storage)
	//
	void ConstructCopy(const TSmallStringStorage& Other)
	{
		if (Other.IsSmall())
		{
			CopyInlineBytes(Bytes, Other.Bytes);
		}
		else
		{
			// Heap source. Its logical Num may still be small: shrinking operations performed with EAllowShrinking::No (e.g. Pop/RemoveAt/RightChopInline), and Empty(Slack)/Reset(Size) with a large slack, intentionally keep the heap allocation while reducing Num.
			// So copy into the tightest representation that fits rather than assuming a heap source needs a heap copy.
			const SizeType Num = Other.Heap.ArrayNum;
			if (Num <= MaxSmallNum)
			{
				CopyInlineBytes(Small, Other.Heap.Data);
				SetSmallNum(Num);
			}
			else
			{
				const SizeType Capacity = QuantizeReserveCapacity(Num);
				ElementType* NewPtr = AllocateBytes(Capacity);
				FMemory::Memcpy(NewPtr, Other.Heap.Data, (SIZE_T)Num * sizeof(ElementType));
				Heap.Data     = NewPtr;
				Heap.ArrayNum = Num;
				SetHeapCapacityAndFlag(Capacity);
			}
		}
	}

	FORCEINLINE void ConstructMove(TSmallStringStorage&& Other)
	{
		// Steal everything (inline bytes or heap pointer), then leave the source as a valid empty string.
		CopyInlineBytes(Bytes, Other.Bytes);
		Other.SetSmallNum(0);
	}

	void RemoveAtImpl(SizeType Index, SizeType Count, EAllowShrinking AllowShrinking)
	{
		const SizeType NumEl = Num();
		checkSlow(Index >= 0 && Count >= 0 && Index + Count <= NumEl);

		ElementType*   Data      = GetData();
		const SizeType NumToMove = NumEl - Index - Count;
		if (NumToMove > 0)
		{
			FMemory::Memmove(Data + Index, Data + Index + Count, (SIZE_T)NumToMove * sizeof(ElementType));
		}
		SetNumUnchecked(NumEl - Count);

		if (UE::EnumEquals(AllowShrinking, EAllowShrinking::Yes))
		{
			ConditionalShrinkToInline();
		}
	}

	FORCEINLINE bool IsValidIndex(SizeType Index) const
	{
		return Index >= 0 && Index < Num();
	}

public:
	[[nodiscard]] FORCEINLINE TSmallStringStorage()
	{
		SetSmallNum(0);
	}

	/** Explicit consteval constructor for constant-initialized (compile-time empty) strings. */
	[[nodiscard]] explicit consteval TSmallStringStorage(EConstEval)
		: Bytes{}
	{
		// Operate on Bytes (not Small) so this is valid for multi-byte element types, where FlagByte is not a valid Small index. remaining == MaxSmallNum => Num()==0 (empty).
		Bytes[FlagByte] = (uint8)MaxSmallNum;
	}

	[[nodiscard]] TSmallStringStorage(const TSmallStringStorage& Other)
	{
		ConstructCopy(Other);
	}

	[[nodiscard]] TSmallStringStorage(TSmallStringStorage&& Other) noexcept
	{
		ConstructMove((TSmallStringStorage&&)Other);
	}

	/** Create a copy of Other with capacity for Other.Num() + ExtraSlack presented elements. */
	[[nodiscard]] TSmallStringStorage(const TSmallStringStorage& Other, SizeType ExtraSlack)
	{
		checkSlow(ExtraSlack >= 0);
		const SizeType NumEl = Other.Num();
		const SizeType Capacity = NumEl + ExtraSlack;
		if (Capacity <= MaxSmallNum)
		{
			CopyInlineBytes(Small, Other.GetData());
			SetSmallNum(NumEl);
		}
		else
		{
			const SizeType HeapCapacity = QuantizeReserveCapacity(Capacity);
			ElementType* NewPtr = AllocateBytes(HeapCapacity);
			if (NumEl > 0)
			{
				FMemory::Memcpy(NewPtr, Other.GetData(), (SIZE_T)NumEl * sizeof(ElementType));
			}
			Heap.Data     = NewPtr;
			Heap.ArrayNum = NumEl;
			SetHeapCapacityAndFlag(HeapCapacity);
		}
	}

	/** Move Other, ensuring the result has capacity for Other.Num() + ExtraSlack presented elements. */
	[[nodiscard]] TSmallStringStorage(TSmallStringStorage&& Other, SizeType ExtraSlack)
	{
		checkSlow(ExtraSlack >= 0);
		const SizeType NumEl = Other.Num();
		const SizeType Capacity = NumEl + ExtraSlack;

		if (Other.IsHeap() && Other.HeapMax() >= Capacity)
		{
			// The existing allocation already has enough capacity - steal it wholesale.
			CopyInlineBytes(Bytes, Other.Bytes);
			Other.SetSmallNum(0);
		}
		else
		{
			if (Capacity <= MaxSmallNum)
			{
				CopyInlineBytes(Small, Other.GetData());
				SetSmallNum(NumEl);
			}
			else
			{
				const SizeType HeapCapacity = QuantizeReserveCapacity(Capacity);
				ElementType* NewPtr = AllocateBytes(HeapCapacity);
				if (NumEl > 0)
				{
					FMemory::Memcpy(NewPtr, Other.GetData(), (SIZE_T)NumEl * sizeof(ElementType));
				}
				Heap.Data     = NewPtr;
				Heap.ArrayNum = NumEl;
				SetHeapCapacityAndFlag(HeapCapacity);
			}
			Other.FreeIfHeap();
			Other.SetSmallNum(0);
		}
	}

	TSmallStringStorage& operator=(const TSmallStringStorage& Other)
	{
		if (this != &Other)
		{
			FreeIfHeap();
			ConstructCopy(Other);
		}
		return *this;
	}

	TSmallStringStorage& operator=(TSmallStringStorage&& Other) noexcept
	{
		if (this != &Other)
		{
			FreeIfHeap();
			ConstructMove((TSmallStringStorage&&)Other);
		}
		return *this;
	}

	~TSmallStringStorage()
	{
		FreeIfHeap();
	}

	//
	// Intrusive TOptional<> 'unset' state
	//
	static constexpr bool bHasIntrusiveUnsetOptionalState = true;
	using IntrusiveUnsetOptionalStateType = TSmallStringStorage;

	[[nodiscard]] explicit TSmallStringStorage(FIntrusiveUnsetOptionalState)
	{
		Bytes[FlagByte] = Tombstone;
	}
	[[nodiscard]] bool operator==(FIntrusiveUnsetOptionalState) const
	{
		return Bytes[FlagByte] == Tombstone;
	}

	[[nodiscard]] FORCEINLINE ElementType* GetData()
	{
		return IsSmall() ? Small : Heap.Data;
	}
	[[nodiscard]] FORCEINLINE const ElementType* GetData() const
	{ 
		return const_cast<TSmallStringStorage*>(this)->GetData();
	}

	// Move the contents into a TArray, leaving this storage as a valid empty string.
	[[nodiscard]] TArray<ElementType, AllocatorType> MoveToArray()
	{
		TArray<ElementType, AllocatorType> Result;
		if (IsHeap())
		{
			static_assert(sizeof(TArray<ElementType, AllocatorType>) == sizeof(FHeapRep), "MoveToArray relies on TArray<ElementType, AllocatorType> having the same layout as FHeapRep.");
			//TODO: add offset_of assert for each member?

			*reinterpret_cast<FHeapRep*>(&Result) = FHeapRep{ Heap.Data, Heap.ArrayNum, HeapMax() };	// Have to explicitly init it with HeapMax() to mask off top 2 bits
		}
		else if (const SizeType Num = SmallNum())
		{
			Result = TArray<ElementType, AllocatorType>(Small, Num);
		}

		// Reset to a valid empty string so the destructor won't free the now-transferred buffer.
		SetSmallNum(0);
		return Result;
	}

	[[nodiscard]] FORCEINLINE SizeType Num() const
	{
		return IsSmall() ? SmallNum() : Heap.ArrayNum;
	}

	[[nodiscard]] FORCEINLINE SizeType GetSlack() const
	{
		return Max() - Num();
	}

	[[nodiscard]] FORCEINLINE SIZE_T GetAllocatedSize() const
	{
		return IsHeap() ? (SIZE_T)HeapMax() * sizeof(ElementType) : 0;
	}

	[[nodiscard]] FORCEINLINE ElementType& operator[](SizeType Index)
	{
		checkSlow(IsValidIndex(Index));
		return GetData()[Index];
	}
	[[nodiscard]] UE_REWRITE const ElementType& operator[](SizeType Index) const
	{
		return (*const_cast<TSmallStringStorage*>(this))[Index];
	}

	//
	// Capacity management
	//
	UE_REWRITE void Reserve(SizeType Number)
	{
		checkSlow(Number >= 0);
		if (Number > Max())
		{
			GrowTo(Number, /*bAllowSlack*/ false);
		}
	}

	void Empty(SizeType Slack = 0)
	{
		checkSlow(Slack >= 0);
		if (IsHeap())
		{
			if (Slack > MaxSmallNum)
			{
				const SizeType Capacity = QuantizeReserveCapacity(Slack);
				if (Capacity != HeapMax())
				{
					Heap.Data = (ElementType*)FMemory::Realloc(Heap.Data, (SIZE_T)Capacity * sizeof(ElementType));
					SetHeapCapacityAndFlag(Capacity);
				}
				Heap.ArrayNum = 0;
				return;
			}
			FMemory::Free(Heap.Data);
			SetSmallNum(0);
		}
		else
		{
			if (Slack > MaxSmallNum)
			{
				const SizeType Capacity = QuantizeReserveCapacity(Slack);
				ElementType* NewPtr = AllocateBytes(Capacity);
				Heap.Data     = NewPtr;
				Heap.ArrayNum = 0;
				SetHeapCapacityAndFlag(Capacity);
			}
			else
			{
				SetSmallNum(0);
			}
		}
	}

	void Reset(SizeType NewSize = 0)
	{
		checkSlow(NewSize >= 0);
		if (NewSize > Max())
		{
			// Should be two separate calls to free and alloc instead of one realloc as realloc might do the same two calls + memcpy old data over and we don't want that extra memcpy
			FreeIfHeap();
			const SizeType Capacity = QuantizeReserveCapacity(NewSize);
			ElementType* NewPtr = AllocateBytes(Capacity);
			Heap.Data     = NewPtr;
			Heap.ArrayNum = 0;
			SetHeapCapacityAndFlag(Capacity);
		}
		else
		{
			SetNumUnchecked(0);
		}
	}

	void Shrink()
	{
		if (IsHeap())
		{
			if (Heap.ArrayNum <= MaxSmallNum)
			{
				ConditionalShrinkToInline();
			}
			else if (HeapMax() > Heap.ArrayNum)
			{
				// Realloc only when there is enough excess slack to free
				const SizeType NewMax = ::DefaultCalculateSlackShrink<SizeType>(Heap.ArrayNum, HeapMax(), sizeof(ElementType), /*bAllowQuantize*/ true);
				if (NewMax != HeapMax())
				{
					Heap.Data = (ElementType*)FMemory::Realloc(Heap.Data, (SIZE_T)NewMax * sizeof(ElementType));
					SetHeapCapacityAndFlag(NewMax);
				}
			}
		}
	}

	//
	// Element mutation
	//
	SizeType AddUninitialized(SizeType Count = 1)
	{
		checkSlow(Count >= 0);
		const SizeType Old = Num();
		GrowTo(Old + Count, /*bAllowSlack*/ true);
		SetNumUnchecked(Old + Count);
		return Old;
	}

	void SetNumUninitialized(SizeType NewNum, EAllowShrinking AllowShrinking = EAllowShrinking::Default)
	{
		if (NewNum > Num())
		{
			GrowTo(NewNum, /*bAllowSlack*/ false);
			SetNumUnchecked(NewNum);
		}
		else
		{
			SetNumUnchecked(NewNum);
			if (UE::EnumEquals(AllowShrinking, EAllowShrinking::Yes))
			{
				ConditionalShrinkToInline();
			}
		}
	}

	void SetNum(SizeType NewNum, EAllowShrinking AllowShrinking = EAllowShrinking::Default)
	{
		const SizeType Old = Num();
		if (NewNum > Old)
		{
			GrowTo(NewNum, /*bAllowSlack*/ false);
			SetNumUnchecked(NewNum);
			FMemory::Memzero(GetData() + Old, (SIZE_T)(NewNum - Old) * sizeof(ElementType));
		}
		else
		{
			SetNumUnchecked(NewNum);
			if (UE::EnumEquals(AllowShrinking, EAllowShrinking::Yes))
			{
				ConditionalShrinkToInline();
			}
		}
	}

	SizeType Add(ElementType Element)
	{
		const SizeType Index = AddUninitialized(1);
		GetData()[Index] = Element;
		return Index;
	}

	void Append(const ElementType* Ptr, SizeType Count)
	{
		check(Ptr != nullptr && Count >= 0);

		const SizeType Old = AddUninitialized(Count);
		FMemory::Memcpy(GetData() + Old, Ptr, (SIZE_T)Count * sizeof(ElementType));
	}

	SizeType Insert(ElementType Element, SizeType Index)
	{
		const SizeType Old = Num();
		checkSlow(Index >= 0 && Index <= Old);
		GrowTo(Old + 1, /*bAllowSlack*/ true);
		SetNumUnchecked(Old + 1);
		ElementType* Data = GetData();
		FMemory::Memmove(Data + Index + 1, Data + Index, (SIZE_T)(Old - Index) * sizeof(ElementType));
		Data[Index] = Element;
		return Index;
	}

	SizeType Insert(const ElementType* Ptr, SizeType Count, SizeType Index)
	{
		const SizeType Old = Num();
		checkSlow(Index >= 0 && Index <= Old && Count >= 0);
		GrowTo(Old + Count, /*bAllowSlack*/ true);
		SetNumUnchecked(Old + Count);
		ElementType* Data = GetData();
		FMemory::Memmove(Data + Index + Count, Data + Index, (SIZE_T)(Old - Index) * sizeof(ElementType));
		FMemory::Memcpy(Data + Index, Ptr, (SIZE_T)Count * sizeof(ElementType));
		return Index;
	}

	ElementType Pop(EAllowShrinking AllowShrinking = EAllowShrinking::Yes)
	{
		const SizeType NumEl = Num();
		checkSlow(NumEl > 0);
		ElementType Result = GetData()[NumEl - 1];
		SetNumUnchecked(NumEl - 1);
		if (UE::EnumEquals(AllowShrinking, EAllowShrinking::Yes))
		{
			ConditionalShrinkToInline();
		}
		return Result;
	}

	void RemoveAt(SizeType Index, EAllowShrinking AllowShrinking = EAllowShrinking::Yes)
	{
		RemoveAtImpl(Index, 1, AllowShrinking);
	}

	void RemoveAt(SizeType Index, SizeType Count, EAllowShrinking AllowShrinking = EAllowShrinking::Yes)
	{
		RemoveAtImpl(Index, Count, AllowShrinking);
	}

	//
	// Search
	//
	[[nodiscard]] bool Find(const ElementType& Item, SizeType& Index) const
	{
		const ElementType* Data  = GetData();
		const SizeType     NumEl = Num();
		for (SizeType i = 0; i < NumEl; ++i)
		{
			if (Data[i] == Item)
			{
				Index = i;
				return true;
			}
		}
		Index = INDEX_NONE;
		return false;
	}

	[[nodiscard]] bool FindLast(const ElementType& Item, SizeType& Index) const
	{
		const ElementType* Data = GetData();
		for (SizeType i = Num(); i > 0; )
		{
			--i;
			if (Data[i] == Item)
			{
				Index = i;
				return true;
			}
		}
		Index = INDEX_NONE;
		return false;
	}

	template <typename Predicate>
	[[nodiscard]] SizeType FindLastByPredicate(Predicate Pred, SizeType Count) const
	{
		checkSlow(Count >= 0 && Count <= Num());
		const ElementType* Data = GetData();
		for (SizeType i = Count; i > 0; )
		{
			--i;
			if (Pred(Data[i]))
			{
				return i;
			}
		}
		return INDEX_NONE;
	}

	template <typename ArchiveType>
	void CountBytes(ArchiveType& Ar) const
	{
		Ar.CountBytes((SIZE_T)Num() * sizeof(ElementType), (SIZE_T)Max() * sizeof(ElementType));
	}

	//
	// Iterators
	//
	using TIterator      = TIndexedContainerIterator<      TSmallStringStorage,       ElementType, SizeType>;
	using TConstIterator = TIndexedContainerIterator<const TSmallStringStorage, const ElementType, SizeType>;

	[[nodiscard]] TIterator      CreateIterator()            { return TIterator(*this); }
	[[nodiscard]] TConstIterator CreateConstIterator() const { return TConstIterator(*this); }

	using RangedForIteratorType             =       ElementType*;
	using RangedForConstIteratorType        = const ElementType*;
	using RangedForReverseIteratorType      = UE::TReversePointerIterator<      ElementType>;
	using RangedForConstReverseIteratorType = UE::TReversePointerIterator<const ElementType>;

	[[nodiscard]] FORCEINLINE RangedForIteratorType             begin()        { return GetData(); }
	[[nodiscard]] FORCEINLINE RangedForConstIteratorType        begin() const  { return GetData(); }
	[[nodiscard]] FORCEINLINE RangedForIteratorType             end()          { return GetData() + Num(); }
	[[nodiscard]] FORCEINLINE RangedForConstIteratorType        end() const    { return GetData() + Num(); }
	[[nodiscard]] FORCEINLINE RangedForReverseIteratorType      rbegin()       { return RangedForReverseIteratorType(GetData() + Num()); }
	[[nodiscard]] FORCEINLINE RangedForConstReverseIteratorType rbegin() const { return RangedForConstReverseIteratorType(GetData() + Num()); }
	[[nodiscard]] FORCEINLINE RangedForReverseIteratorType      rend()         { return RangedForReverseIteratorType(GetData()); }
	[[nodiscard]] FORCEINLINE RangedForConstReverseIteratorType rend() const   { return RangedForConstReverseIteratorType(GetData()); }
};

} // namespace UE::Core::Private

template <typename InElementType, int32 InInlineBytes, typename InAllocatorType>
struct TIsZeroConstructType<::UE::Core::Private::TSmallStringStorage<InElementType, InInlineBytes, InAllocatorType>>
{
	static constexpr bool Value = false;
};
