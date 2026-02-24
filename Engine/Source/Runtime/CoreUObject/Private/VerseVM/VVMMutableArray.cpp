// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMMutableArray.h"

#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMArrayBaseInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMMutableArrayInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VMutableArray);
DEFINE_TRIVIAL_VISIT_REFERENCES(VMutableArray);
TGlobalTrivialEmergentTypePtr<&VMutableArray::StaticCppClassInfo> VMutableArray::GlobalTrivialEmergentType;

void VMutableArray::Reset(FAllocationContext Context)
{
	SetBufferWithStoreBarrier(Context, VBuffer());
}

void VMutableArray::ResetTransactionally(FAllocationContext Context)
{
	SetBufferWithStoreBarrier<EWriteMode::Transactional>(Context, VBuffer());
}

void VMutableArray::CopyRange(uint32 SrcIndex, uint32 DstIndex, uint32 NumElements)
{
	// CopyRange only implements a forwards copy, so ranges are only allowed to overlap if SrcIndex >= DstIndex.
	// When this was written, the API surface of VMutableArray could never cause a backwards copy to occur.
	// (If you hit this DIE, just add a backwards copy loop to the VValue case below.)
	V_DIE_UNLESS(SrcIndex >= DstIndex || SrcIndex + NumElements <= DstIndex);

	uint8* Data = GetData<uint8>();
	V_DIE_UNLESS(GetArrayType() == EArrayType::VValue);
	// Since VValues can contain pointers, and GC might run concurrently, we make sure to copy
	// entire VValues at a time so no element is in an invalid state at any time (assuming we
	// run on a 64-bit processor, which is true for all platforms currently supported by UE).
	// GC might see the same element twice, but that doesn't hurt.
	checkSlow(IsAligned(Data, sizeof(VValue)));
	static_assert(sizeof(VValue) == sizeof(uint64), "VValue is expected to fit in a uint64");
	uint64* Dst = BitCast<uint64*>(Data) + DstIndex;
	uint64* Src = BitCast<uint64*>(Data) + SrcIndex;
	for (uint32 Index = 0; Index < NumElements; ++Index)
	{
		Dst[Index] = Src[Index];
	}
}

void VMutableArray::Truncate(uint32 ElementsToRemove)
{
	// No fence is needed since it doesn't matter if GC sees the old or new state
	Buffer.Get().GetHeader()->NumValues -= ElementsToRemove;

	// TODO: reclaim memory if the buffer is mostly empty.
}

void VMutableArray::RemoveRange(uint32 StartIndex, uint32 RemoveCount)
{
	checkSlow(Num() - StartIndex >= RemoveCount);

	uint32 Remainder = Num() - StartIndex - RemoveCount;
	if (Remainder > 0)
	{
		// Copy the remainder of the array to close the gap
		CopyRange(StartIndex + RemoveCount, StartIndex, Remainder);
	}

	// Truncate the final elements of the array.
	Truncate(RemoveCount);
}

void VMutableArray::RemoveSwap(uint32 RemoveIndex)
{
	uint32 Length = Num();
	checkSlow(RemoveIndex < Length);

	if (RemoveIndex < Length - 1)
	{
		// Copy the last element so that it overwrites our target element.
		CopyRange(Length - 1, RemoveIndex, 1);
	}

	// Truncate the last element in the array.
	Truncate(1);
}

FOpResult VMutableArray::FreezeImpl(FAllocationContext Context, VTask* Task, FOp* AwaitPC)
{
	V_DIE_UNLESS(GetArrayType() == EArrayType::VValue || GetArrayType() == EArrayType::None);

	// For arrays of VValues, we need to individually unwrap, freeze and clone each element.
	VArray& FrozenArray = VArray::New(Context, Num(), [&](uint32 Index) -> VValue {
		VValue Element = UnwrapTransparentRef(
			Context,
			GetValue(Index),
			Task,
			AwaitPC,
			[&](VValue Element) {
				AUTORTFM_SANITIZER_DISABLE_SCOPE();
				SetValue(Context, Index, Element);
			});
		FOpResult Result = VValue::Freeze(Context, Element, Task, AwaitPC);
		V_DIE_UNLESS(Result.IsReturn()); // Values inside a Verse-native array should always be valid.
		return Result.Value;
	});

	V_RETURN(FrozenArray);
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
