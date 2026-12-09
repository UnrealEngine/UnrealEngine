// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"

namespace Electra
{

class FBitstreamReader
{
public:
	FBitstreamReader() = default;

	FBitstreamReader(const void* InData, uint64 InDataSize, uint64 StartBytePosition = 0, uint32 StartBitPosition = 0)
	{
		SetData(InData, InDataSize, StartBytePosition, StartBitPosition);
	}

	void SetData(const void* InData, uint64 InDataSize, uint64 StartBytePosition = 0, uint32 StartBitPosition = 0)
	{
		check(InData && InDataSize && StartBitPosition < 8);
		bRanOver = false;
		Data = (const uint8*)InData;
		DataSize = InDataSize;
		BitPosition = StartBitPosition & 7;
		// In case the read position exceeds the given size set the positions to the end.
		if ((BytePosition = StartBytePosition) >= DataSize)
		{
			BytePosition = DataSize;
			BitPosition = 0;
		}
	}

	// Aligned to the start of the next byte if necessary.
	void AlignToByte()
	{
		if ((BitPosition & 7) != 0)
		{
			BitPosition = 0;
			++BytePosition;
		}
	}

	// Returns whether or not the reader is currently aligned to a byte.
	bool IsByteAligned() const
	{
		return (BitPosition & 7) == 0;
	}

	// Returns whether or not the previous reading of bits exceeded the length of the bitstream.
	bool RanOver() const
	{
		return bRanOver;
	}

	// Returns the byte aligned (rounded down) pointer to the remaining data.
	const void* GetRemainingData() const
	{
		return Data ? Data + BytePosition : nullptr;
	}

	// Returns the number of bytes left in the bitstream, including the currently active byte when the position is not byte aligned.
	uint64 GetRemainingByteLength() const
	{
		return DataSize > BytePosition ? DataSize - BytePosition : 0;
	}

	// Returns the current byte position (the start of the byte where bits are read from).
	uint32 GetBytePosition() const
	{
		return BytePosition;
	}

	// Returns the current bit position (0-7) in the active byte.
	uint32 GetBitPosition() const
	{
		return BitPosition;
	}

	// Returns the number of remaining bits.
	uint64 GetRemainingBits() const
	{
		const uint64 rb = GetRemainingByteLength();
		return rb ? rb * 8 - BitPosition : 0;
	}

	// Copies bytes from the current byte position, which must be byte aligned. Returns false and copies nothing if not aligned. Advances the read position.
	bool GetAlignedBytes(uint8* To, uint64 nBytes)
	{
		if (IsByteAligned() && GetRemainingByteLength() >= nBytes)
		{
			FMemory::Memcpy(To, GetRemainingData(), nBytes);
			BytePosition += nBytes;
			return true;
		}
		return false;
	}

	// Skips over the given number of bytes. Bit position does not change unless the skip exceeds the remaining data length.
	void SkipBytes(uint64 nBytes)
	{
		BytePosition += nBytes;
		if (BytePosition > DataSize)
		{
			BytePosition = DataSize;
			BitPosition = 0;
			bRanOver = true;
		}
		else if (BytePosition == DataSize && !IsByteAligned())
		{
			BitPosition = 0;
			bRanOver = true;
		}
	}

	// Skips over the given number of bits.
	void SkipBits(uint64 nBits)
	{
		SkipBytes(nBits >> 3);
		GetBits(nBits & 7);
	}

	// Returns the next n bits (at most 32) and advances the position. Returns 0 when there are insufficient bits.
	uint32 GetBits(uint64 nBits)
	{
		checkf(nBits <= 32, TEXT("This function can return at most 32 bits!"));
		if (nBits == 0 || nBits > 32 || RanOver())
		{
			return 0;
		}
		else if (nBits > GetRemainingBits())
		{
			BytePosition = DataSize;
			BitPosition = 0;
			bRanOver = true;
			return 0;
		}
		else
		{
			uint32 rv = PeekBits(nBits);
			uint32 bp = BitPosition + nBits;
			BytePosition += bp >> 3;
			BitPosition = bp & 7;
			return rv;
		}
	}

	// Returns the next n bits (at most 32) without advancing the position. Returns 0 when there are insufficient bits.
	uint32 PeekBits(uint64 nBits) const
	{
		checkf(nBits <= 32, TEXT("This function can return at most 32 bits!"));
		if (nBits == 0 || nBits > 32 || RanOver())
		{
			return 0;
		}
		else if (nBits > GetRemainingBits())
		{
			return 0;
		}
		else
		{
			uint32 bytePos = BytePosition + (BitPosition >> 3);
			uint32 bitPos = BitPosition & 7;

			uint32 w;
			const uint64 rl = GetRemainingByteLength();
			if (rl >= 4)
			{
				w = ((uint32)Data[bytePos + 0] << 24) | ((uint32)Data[bytePos + 1] << 16) | ((uint32)Data[bytePos + 2] << 8) | (uint32)Data[bytePos + 3];
			}
			else if (rl == 3)
			{
				w = ((uint32)Data[bytePos + 0] << 24) | ((uint32)Data[bytePos + 1] << 16) | ((uint32)Data[bytePos + 2] << 8);
			}
			else if (rl == 2)
			{
				w = ((uint32)Data[bytePos + 0] << 24) | ((uint32)Data[bytePos + 1] << 16);
			}
			else if (rl == 1)
			{
				w = ((uint32)Data[bytePos + 0] << 24);
			}
			else
			{
				w = 0;
			}

			if (bitPos == 0)
			{
				w = w >> (32 - nBits);
				return w;
			}
			else
			{
				uint32 w0 = w;
				uint8 w1;
				if (rl > 4)
				{
					w1 = *(const uint8*)(Data + bytePos + 4);
				}
				else
				{
					w1 = 0;
				}
				w = (w0 << bitPos) | uint32(w1 >> (8 - bitPos));
				w = w >> (32 - nBits);
				return w;
			}
		}
	}

	// Returns the next n bits (at most 64) and advances the position. Returns 0 when there are insufficient bits.
	uint64 GetBits64(uint64 nBits)
	{
		checkf(nBits <= 64, TEXT("This function can return at most 64 bits!"));
		if (nBits == 0 || nBits > 64 || RanOver())
		{
			return 0;
		}
		else if (nBits <= 32)
		{
			return GetBits(nBits);
		}
		else
		{
			uint32 upper = GetBits(nBits - 32);
			if (!bRanOver)
			{
				uint32 lower = GetBits(32);
				return !bRanOver ? ((uint64(upper) << 32ULL) | uint64(lower)) : 0;
			}
		}
		return 0;
	}

protected:
	const uint8* Data = nullptr;
	uint64 DataSize = 0;
	uint64 BytePosition = 0;
	uint32 BitPosition = 0;
	bool bRanOver = false;
};





struct FElectraByteReader
{
	FElectraByteReader(const void* InData, int64 DataSize)
		: Data((const uint8*)InData)
		, NumBytesToGo(DataSize)
	{ }

	bool ReadByte(uint8& To)
	{
		if (NumBytesToGo)
		{
			To = *Data++;
			--NumBytesToGo;
			return true;
		}
		return false;
	}

	bool ReadByte(uint16& To)
	{
		if (NumBytesToGo >= sizeof(uint16))
		{
			uint16 hi = *Data++;
			uint16 lo = *Data++;
			NumBytesToGo -= sizeof(uint16);
			To = (hi << 8) | lo;
			return true;
		}
		return false;
	}

	bool ReadBytes(uint8* To, int64 num)
	{
		if (NumBytesToGo >= num)
		{
			FMemory::Memcpy(To, Data, num);
			Data += num;
			NumBytesToGo -= num;
			return true;
		}
		return false;
	}

	int64 BytesRemaining() const
	{
		return NumBytesToGo;
	}

private:
	const uint8* Data = nullptr;
	int64 NumBytesToGo = 0;
};


class FBitstreamWriter
{
public:
	FBitstreamWriter()
	{
		Buffer.SetNumZeroed(256);
	}
	void PutBits(uint32 InValue, uint32 InNumBits)
	{
		check(InNumBits != 0);
		check(InNumBits <= 32);
		uint32 Mask = 1U << (InNumBits-1);
		while(Mask)
		{
			PutBit((InValue & Mask) != 0 ? 1 : 0);
			Mask >>= 1;
		}
	}
	void PutBits64(uint64 InValue, uint32 InNumBits)
	{
		uint32 Upper = static_cast<uint32>(InValue >> 32U);
		uint32 Lower = static_cast<uint32>(InValue);
		if (InNumBits > 32)
		{
			const uint32 nb = InNumBits - 32;
			PutBits(Upper, nb);
			InNumBits -= nb;
		}
		PutBits(Lower, InNumBits);
	}
	void AlignToBytes(uint32 InFillBitsWith)
	{
		if (BitPosition)
		{
			do
			{
				PutBit(InFillBitsWith);
			} while(BitPosition);
		}
	}
	uint32 GetNumBits() const
	{
		return BytePosition * 8 + BitPosition;
	}
	uint32 GetNumBytesUsed() const
	{
		return (GetNumBits() + 7) / 8;
	}
	bool IsByteAligned() const
	{
		return BitPosition == 0;
	}
	void GetArray(TArray<uint8>& OutArray)
	{
		Buffer.SetNum(GetNumBytesUsed());
		OutArray = MoveTemp(Buffer);
		BytePosition = 0;
		BitPosition = 0;
		Buffer.SetNumZeroed(256);
	}
private:
	void PutBit(uint32 InBit)
	{
		InBit <<= (7 - BitPosition);
		check(Buffer.Num());
		Buffer[BytePosition] |= (uint8)InBit;
		if (++BitPosition == 8)
		{
			BitPosition = 0;
			if (++BytePosition >= (uint32)Buffer.Num())
			{
				Buffer.SetNumZeroed(Buffer.Num() + 256);
			}
		}
	}
	TArray<uint8> Buffer;
	uint32 BytePosition = 0;
	uint32 BitPosition = 0;
};

} // namespace Electra
