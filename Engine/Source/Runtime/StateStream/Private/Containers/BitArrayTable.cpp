// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/BitArrayTable.h"

namespace UE::StateStream::Private
{
	FBitArrayTable::FBitArrayTable(const int32 NumFixed)
	{
		FixedArrays.SetNum(NumFixed);
	}

	void FBitArrayTable::ResetAllBits(const int32 NumBits)
	{
		for (FChunkedBitArray& Bits : FixedArrays)
		{
			Bits.ClearAllBits();
			Bits.PadToNum(NumBits);
		}
		for (uint32 Index = 0, NumArrays = BitArrays.Num(); Index < NumArrays; ++Index)
		{
			FChunkedBitArray& Bits = BitArrays[Index];
			Bits.ClearAllBits();
			Bits.PadToNum(NumBits);
		}
	}

	void FBitArrayTable::EmptyAllBits()
	{
		for (FChunkedBitArray& Bits : FixedArrays)
		{
			Bits.EmptyAllBits();
		}
		for (uint32 Index = 0, NumArrays = BitArrays.Num(); Index < NumArrays; ++Index)
		{
			BitArrays[Index].EmptyAllBits();
		}
	}

	uint64 FBitArrayTable::GetAllocatedSize() const
	{
		// The arrays, every slot of the added ones' bucket, and each array's words
		uint64 AllocatedSize = FixedArrays.GetAllocatedSize() + BitArrays.GetAllocatedSize();
		for (const FChunkedBitArray& Bits : FixedArrays)
		{
			AllocatedSize += Bits.GetAllocatedSize();
		}
		for (uint32 Index = 0, NumArrays = BitArrays.Num(); Index < NumArrays; ++Index)
		{
			AllocatedSize += BitArrays[Index].GetAllocatedSize();
		}
		return AllocatedSize;
	}

	FChunkedBitArray& FBitArrayTable::GrowToCover(const int32 Id, const int32 Index)
	{
		if (Id < FixedArrays.Num())
		{
			FChunkedBitArray& FixedBits = FixedArrays[Id];
			FixedBits.PadToNum(Index + 1);
			return FixedBits;
		}

		// Constructed before the count is published, so readers (FindBits) never see an unconstructed array
		BitArrays.GrowToNumConstructed(static_cast<uint32>(Id - FixedArrays.Num()) + 1, FChunkedBitArray());
		FChunkedBitArray& Bits = BitArrays[static_cast<uint32>(Id - FixedArrays.Num())];
		Bits.PadToNum(Index + 1);
		return Bits;
	}
}
