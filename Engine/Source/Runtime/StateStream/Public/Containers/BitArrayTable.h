// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ChunkedBitArray.h"
#include "Containers/Pow2ChunkedArray.h"

namespace UE::StateStream::Private
{

/** Bit arrays by id, bucket-stable: a reader of one never sees it move as the table grows. The first NumFixed ids exist from
 *  the start, in an array sized once, the others are added on demand. One writer thread; readers find an array once it is
 *  constructed. */
class FBitArrayTable
{
public:
	STATESTREAM_API explicit FBitArrayTable(const int32 NumFixed);

	/** A fixed id's array, or one added already */
	FORCEINLINE FChunkedBitArray& GetBits(const int32 Id)
	{
		return Id < FixedArrays.Num() ? FixedArrays[Id] : BitArrays[static_cast<uint32>(Id - FixedArrays.Num())];
	}

	FORCEINLINE const FChunkedBitArray& GetBits(const int32 Id) const
	{
		return Id < FixedArrays.Num() ? FixedArrays[Id] : BitArrays[static_cast<uint32>(Id - FixedArrays.Num())];
	}

	/** The array of an id, null when not added yet. Any thread. */
	FORCEINLINE const FChunkedBitArray* FindBits(const int32 Id) const
	{
		return Id < FixedArrays.Num() ? &FixedArrays[Id] : BitArrays.GetPtr(static_cast<uint32>(Id - FixedArrays.Num()));
	}

	/** Whether the array of an id holds the bit, false when not added yet */
	FORCEINLINE bool IsBitSet(const int32 Id, const int32 Index) const
	{
		const FChunkedBitArray* const Bits = FindBits(Id);
		return Bits && Bits->IsSet(Index);
	}

	/** The array of an id, added and grown when needed to cover the bit. Writer thread. */
	FORCEINLINE FChunkedBitArray& CoverBit(const int32 Id, const int32 Index)
	{
		FChunkedBitArray* const Bits = const_cast<FChunkedBitArray*>(FindBits(Id));
		return Bits && Index < Bits->Num() ? *Bits : GrowToCover(Id, Index);
	}

	/** Every array emptied and covering NumBits bits. Writer thread. */
	STATESTREAM_API void ResetAllBits(const int32 NumBits);

	/** Every array emptied, its memory let go of. Writer thread, no reader. */
	STATESTREAM_API void EmptyAllBits();

	/** Bytes of the arrays */
	STATESTREAM_API uint64 GetAllocatedSize() const;

private:
	/** CoverBit's slow path */
	STATESTREAM_API FORCENOINLINE FChunkedBitArray& GrowToCover(const int32 Id, const int32 Index);

	/** The fixed ids' arrays: sized once, never moving */
	TArray<FChunkedBitArray> FixedArrays;

	/** The ids added on demand, from NumFixed */
	FPow2ChunkedArray<FChunkedBitArray> BitArrays;
};

} // namespace UE::StateStream::Private
