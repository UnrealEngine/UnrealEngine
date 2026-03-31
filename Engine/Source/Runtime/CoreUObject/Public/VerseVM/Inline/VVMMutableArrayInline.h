// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/Inline/VVMArrayBaseInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

template <EWriteMode WriteMode /* = EWriteMode::NonTransactional */>
inline void VMutableArray::AddValue(FAllocationContext Context, VValue Value)
{
	static_assert(WriteMode != EWriteMode::Default, "Use EWriteMode::NonTransactional or EWriteMode::Transactional");
	if (!GetData())
	{
		uint32 Num = 0;
		uint32 Capacity = 4;
		VBuffer NewBuffer = VBuffer(Context, Num, Capacity, EArrayType::VValue);

		// If an append is rolled back, the buffer must remain legible to the GC.
		FMemory::Memzero(NewBuffer.GetData(), Capacity * Verse::ByteLength(EArrayType::VValue));

		SetBufferWithStoreBarrier<WriteMode>(Context, NewBuffer);
	}

	V_DIE_UNLESS(GetArrayType() == EArrayType::VValue);

	if (Num() == Capacity())
	{
		uint32 NewCapacity = Capacity() * 2;
		VBuffer NewBuffer = VBuffer(Context, Num(), NewCapacity, EArrayType::VValue);
		if (Num())
		{
			FMemory::Memcpy(NewBuffer.GetData(), GetData(), ByteLength());
		}

		// If an append is rolled back, the buffer must remain legible to the GC.
		uint32 AdditionalCapacity = NewCapacity - Num();
		FMemory::Memzero(NewBuffer.GetData<VValue>() + Num(), AdditionalCapacity * Verse::ByteLength(EArrayType::VValue));

		// We might be copying around a VValue buffer, so we gotta barrier before we expose this buffer to the GC.
		SetBufferWithStoreBarrier<WriteMode>(Context, NewBuffer);
	}

	uint32 Index = Num();
	V_DIE_UNLESS(Index < Capacity());
	SetValue<WriteMode>(Context, Index, Value);
	// The above store needs to happen before the GC sees an updated NumValues.
	StoreStoreFence();
	uint32& NumValues = Buffer.Get().GetHeader()->NumValues;
	if (IsTransactional<WriteMode>())
	{
		AutoRTFM::Assign(NumValues, NumValues + 1);
	}
	else
	{
		++NumValues;
	}
}

inline void VMutableArray::Append(FAllocationContext Context, VArrayBase& Array)
{
	checkSlow(GetArrayType() == EArrayType::VValue || GetArrayType() == EArrayType::None);

	if (!Buffer && Array.Num())
	{
		uint32 Num = 0;
		uint32 Capacity = Array.Num();
		VBuffer NewBuffer = VBuffer(Context, Num, Capacity, EArrayType::VValue);
		// We barrier because the GC needs to see the store to ArrayType/Num if
		// it sees the new buffer.
		SetBufferWithStoreBarrier(Context, NewBuffer);
	}

	for (uint32 Index = 0, End = Array.Num(); Index < End; ++Index)
	{
		AddValue(Context, Array.GetValue(Index));
	}
}

inline VMutableArray& VMutableArray::Concat(FAllocationContext Context, VArrayBase& Lhs, VArrayBase& Rhs)
{
	VMutableArray& NewArray = VMutableArray::New(Context, 0, Lhs.Num() + Rhs.Num());
	NewArray.Append(Context, Lhs);
	NewArray.Append(Context, Rhs);
	return NewArray;
}

inline void VMutableArray::InPlaceMakeImmutable(FAllocationContext Context)
{
	static_assert(std::is_base_of_v<VArrayBase, VArray>);
	static_assert(sizeof(VArray) == sizeof(VArrayBase));
	SetEmergentType(Context, &VArray::GlobalTrivialEmergentType.Get(Context));
}
} // namespace Verse
#endif // WITH_VERSE_VM
