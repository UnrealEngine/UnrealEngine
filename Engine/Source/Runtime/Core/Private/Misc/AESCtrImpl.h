// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "AESImpl.h"

namespace UE::Crypto
{

/** General CVar for CTR/GCM AES HW path (overrides all) */
extern bool GAllowAesHardware;

/** CVar for CTR/GCM AES HW path on ARM, to be removed after testing */
extern bool GAllowArmAesHardware;

/**
 * Increment the low 32 bits of a counter block (big-endian), wrapping mod 2^32. GCM's GCTR advance.
 */
static inline void Inc32(uint8 (&Counter)[16])
{
	uint32 Value = ((uint32)Counter[12] << 24) | ((uint32)Counter[13] << 16) | ((uint32)Counter[14] << 8) | (uint32)Counter[15];

	++Value;

	Counter[12] = (uint8)(Value >> 24);
	Counter[13] = (uint8)(Value >> 16);
	Counter[14] = (uint8)(Value >> 8);
	Counter[15] = (uint8)Value;
}

/**
 * Increment the full 128-bit counter block (big-endian) with carry. Standalone CTR mode's advance.
 */
static inline void Inc128(uint8 (&Counter)[16])
{
	for (int32 Index=15; Index>=0; --Index)
	{
		if (++Counter[Index] != 0)
		{
			break;
		}
	}
}

using FCounterAdvance = void (*)(uint8 (&)[16]);

/**
 * Software keystream XOR from an already-expanded schedule, generic over the increment policy.
 */
template <FCounterAdvance Increment = Inc32>
static inline void GctrXorSW(const FAesExpandedKey& ExpandedKey, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
	uint8 Counter[16];

	FMemory::Memcpy(Counter, InitialCounter, sizeof(Counter));

	constexpr uint32 BlocksPerChunk = 8;
	uint8 CounterBlocks[16 * BlocksPerChunk];
	uint8 Keystream[16 * BlocksPerChunk];
	uint64 Offset = 0;

	while (Offset<NumBytes)
	{
		const uint64 Remaining = NumBytes - Offset;
		const uint64 RemainingBlocks = (Remaining + 15) / 16;
		const uint32 Blocks = (uint32)(RemainingBlocks < BlocksPerChunk ? RemainingBlocks : BlocksPerChunk);

		for (uint32 Block=0; Block<Blocks; ++Block)
		{
			FMemory::Memcpy(CounterBlocks + 16 * Block, Counter, sizeof(Counter));
			Increment(Counter);
		}

		AesEncryptBlocksSW(ExpandedKey, Keystream, CounterBlocks, (uint64)Blocks * 16);

		const uint64 ChunkBytes = (Remaining < (uint64)Blocks * 16) ? Remaining : (uint64)Blocks * 16;

		for (uint64 Index=0; Index<ChunkBytes; ++Index)
		{
			Data[Offset + Index] ^= Keystream[Index];
		}

		Offset += ChunkBytes;
	}
}

/**
 * Convenience overload: expand the raw key, then run the keystream.
 */
template <FCounterAdvance Increment = Inc32>
static inline void GctrXorSW(const uint8* Key, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
	FAesExpandedKey ExpandedKey;

	AesEncryptExpand(&ExpandedKey, Key);
	GctrXorSW<Increment>(ExpandedKey, InitialCounter, Data, NumBytes);
}


#if PLATFORM_CPU_X86_FAMILY
template <FCounterAdvance Increment = Inc32>
static inline void GctrXorX86(const FAesExpandedKeyX86& ExpandedKey, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
	uint8 Counter[16];

	FMemory::Memcpy(Counter, InitialCounter, sizeof(Counter));

	constexpr uint32 BlocksPerChunk = 8;
	uint8 CounterBlocks[16 * BlocksPerChunk];
	uint8 Keystream[16 * BlocksPerChunk];
	uint64 Offset = 0;

	while (Offset<NumBytes)
	{
		const uint64 Remaining = NumBytes - Offset;
		const uint64 RemainingBlocks = (Remaining + 15) / 16;
		const uint32 Blocks = (uint32)(RemainingBlocks < BlocksPerChunk ? RemainingBlocks : BlocksPerChunk);

		for (uint32 Block=0; Block<Blocks; ++Block)
		{
			FMemory::Memcpy(CounterBlocks + 16 * Block, Counter, sizeof(Counter));
			Increment(Counter);
		}

		AesEncryptBlocksKeystreamX86(ExpandedKey, Keystream, CounterBlocks, (uint64)Blocks * 16);

		const uint64 ChunkBytes = Remaining < (uint64)Blocks * 16 ? Remaining : (uint64)Blocks * 16;

		for (uint64 Index=0; Index<ChunkBytes; ++Index)
		{
			Data[Offset + Index] ^= Keystream[Index];
		}

		Offset += ChunkBytes;
	}
}

template <FCounterAdvance Increment = Inc32>
static inline void GctrXorX86(const uint8* Key, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
	FAesExpandedKeyX86 ExpandedKey;

	AesEncryptExpandX86(&ExpandedKey, Key);
	GctrXorX86<Increment>(ExpandedKey, InitialCounter, Data, NumBytes);
}
#endif


#if PLATFORM_CPU_ARM_FAMILY
template <FCounterAdvance Increment = Inc32>
static inline void GctrXorArm(const FAesExpandedKeyArm& ExpandedKey, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
	uint8 Counter[16];

	FMemory::Memcpy(Counter, InitialCounter, sizeof(Counter));

	constexpr uint32 BlocksPerChunk = 8;
	uint8 CounterBlocks[16 * BlocksPerChunk];
	uint8 Keystream[16 * BlocksPerChunk];
	uint64 Offset = 0;

	while (Offset<NumBytes)
	{
		const uint64 Remaining = NumBytes - Offset;
		const uint64 RemainingBlocks = (Remaining + 15) / 16;
		const uint32 Blocks = (uint32)(RemainingBlocks < BlocksPerChunk ? RemainingBlocks : BlocksPerChunk);

		for (uint32 Block=0; Block<Blocks; ++Block)
		{
			FMemory::Memcpy(CounterBlocks + 16 * Block, Counter, sizeof(Counter));
			Increment(Counter);
		}

		AesEncryptBlocksArm(ExpandedKey, Keystream, CounterBlocks, (uint64)Blocks * 16);

		const uint64 ChunkBytes = Remaining < (uint64)Blocks * 16 ? Remaining : (uint64)Blocks * 16;

		for (uint64 Index=0; Index<ChunkBytes; ++Index)
		{
			Data[Offset + Index] ^= Keystream[Index];
		}

		Offset += ChunkBytes;
	}
}

template <FCounterAdvance Increment = Inc32>
static inline void GctrXorArm(const uint8* Key, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
	FAesExpandedKeyArm ExpandedKey;

	AesEncryptExpandArm(&ExpandedKey, Key);
	GctrXorArm<Increment>(ExpandedKey, InitialCounter, Data, NumBytes);
}
#endif

}
