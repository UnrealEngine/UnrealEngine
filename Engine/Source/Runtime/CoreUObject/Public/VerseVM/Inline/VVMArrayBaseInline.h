// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMArrayBase.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{
template <EWriteMode WriteMode>
void VBuffer::SetVValue(FAllocationContext Context, uint32 Index, VValue Value)
{
	checkSlow(GetArrayType() == EArrayType::VValue);
	if constexpr (WriteMode == EWriteMode::Transactional)
	{
		GetData<TWriteBarrier<VValue>>()[Index].SetTransactionally(Context, Value);
	}
	else
	{
		new (&GetData<TWriteBarrier<VValue>>()[Index]) TWriteBarrier<VValue>(Context, Value);
	}
}

template <EWriteMode WriteMode>
void VBuffer::SetInt32(FAllocationContext Context, uint32 Index, int32 Value)
{
	checkSlow(GetArrayType() == EArrayType::Int32);
	int32& Element = GetData<int32>()[Index];
	if constexpr (WriteMode == EWriteMode::Transactional)
	{
		Context.WriteTransactionally(Element, Value);
	}
	else
	{
		Element = Value;
	}
}

template <EWriteMode WriteMode>
void VBuffer::SetChar(FAllocationContext Context, uint32 Index, UTF8CHAR Value)
{
	checkSlow(GetArrayType() == EArrayType::Char8);
	UTF8CHAR& Element = GetData<UTF8CHAR>()[Index];
	if constexpr (WriteMode == EWriteMode::Transactional)
	{
		Context.WriteTransactionally(Element, Value);
	}
	else
	{
		Element = Value;
	}
}

template <EWriteMode WriteMode>
void VBuffer::SetChar32(FAllocationContext Context, uint32 Index, UTF32CHAR Value)
{
	checkSlow(GetArrayType() == EArrayType::Char32);
	UTF32CHAR& Element = GetData<UTF32CHAR>()[Index];
	if constexpr (WriteMode == EWriteMode::Transactional)
	{
		Context.WriteTransactionally(Element, Value);
	}
	else
	{
		Element = Value;
	}
}

inline bool VArrayBase::IsInBounds(uint32 Index) const
{
	return Index < Num();
}

inline VValue VArrayBase::GetValue(uint32 Index) const
{
	checkSlow(IsInBounds(Index));
	switch (GetArrayType())
	{
		case EArrayType::VValue:
			return GetData<VValue>()[Index].Follow();
		case EArrayType::Int32:
			return VValue::FromInt32(GetData<int32>()[Index]);
		case EArrayType::Char8:
			return VValue::Char(GetData<UTF8CHAR>()[Index]);
		case EArrayType::Char32:
			return VValue::Char32(GetData<UTF32CHAR>()[Index]);
		case EArrayType::None:
		default:
			V_DIE("Unhandled EArrayType (%u) encountered!", static_cast<uint32>(GetArrayType()));
	}
}

template <EWriteMode WriteMode /* = EWriteMode::NonTransactional */>
inline void VArrayBase::ConvertDataToVValues(FAllocationContext Context, uint32 NewCapacity)
{
	if (GetArrayType() != EArrayType::VValue)
	{
		uint32 Num = this->Num();
		VBuffer NewBuffer = VBuffer(Context, Num, NewCapacity, EArrayType::VValue);
		for (uint32 Index = 0; Index < Num; ++Index)
		{
			new (&NewBuffer.GetData<TWriteBarrier<VValue>>()[Index]) TWriteBarrier<VValue>(Context, GetValue(Index));
		}

		// If an append is rolled back, the buffer must remain legible to the GC.
		FMemory::Memzero(NewBuffer.GetData<VValue>() + Num, (NewCapacity - Num) * Verse::ByteLength(EArrayType::VValue));

		// We need to see the store to ArrayType/Num/all the VValues before the GC
		// sees the buffer itself.
		SetBufferWithStoreBarrier<WriteMode>(Context, NewBuffer);
	}
}

template <EWriteMode WriteMode /* = EWriteMode::NonTransactional */>
inline void VArrayBase::SetValue(FAllocationContext Context, uint32 Index, VValue Value)
{
	checkSlow(Index < Capacity());
	EArrayType ArrayType = GetArrayType();
	if (ArrayType == EArrayType::VValue)
	{
		SetVValue<WriteMode>(Context, Index, Value);
	}
	else if (V_PGO_UNLIKELY(ArrayType != DetermineArrayType(Value)))
	{
		ConvertDataToVValues<WriteMode>(Context, Capacity());
		SetVValue<WriteMode>(Context, Index, Value);
	}
	else
	{
		switch (ArrayType)
		{
			case EArrayType::Int32:
				SetInt32<WriteMode>(Context, Index, Value.AsInt32());
				break;
			case EArrayType::Char8:
				SetChar<WriteMode>(Context, Index, Value.AsChar());
				break;
			case EArrayType::Char32:
				SetChar32<WriteMode>(Context, Index, Value.AsChar32());
				break;
			case EArrayType::VValue:
			case EArrayType::None:
			default:
				V_DIE("Unhandled EArrayType (%u) encountered!", static_cast<uint32>(ArrayType));
		}
	}
}

inline void VArrayBase::SetValue(FAllocationContext Context, uint32 Index, VValue Value)
{
	SetValue<EWriteMode::NonTransactional>(Context, Index, Value);
}

inline void VArrayBase::SetValueTransactionally(FAllocationContext Context, uint32 Index, VValue Value)
{
	SetValue<EWriteMode::Transactional>(Context, Index, Value);
}

template <typename TArray>
void VArrayBase::SerializeLayoutImpl(FAllocationContext Context, TArray*& This, FStructuredArchiveVisitor& Visitor)
{
	if (Visitor.IsLoading())
	{
		This = &TArray::New(Context);
	}
}

} // namespace Verse
#endif // WITH_VERSE_VM
