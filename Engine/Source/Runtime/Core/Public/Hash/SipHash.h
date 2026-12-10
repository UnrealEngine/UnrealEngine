// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Misc/ByteSwap.h"

namespace UE
{
	/** A 128-bit SipHash key. SipHash resists hash flooding only while the key stays secret. */
	struct FSipHashKey
	{
		uint64 K0 = 0;
		uint64 K1 = 0;

		/** No default key: callers choose MakeRandom() or a fixed key. */
		FSipHashKey() = delete;
		constexpr explicit FSipHashKey(uint64 InK0, uint64 InK1)
			: K0(InK0)
			, K1(InK1)
		{
		}

		/** Returns a random key from FPlatformMisc::GetSecureRandomBytes(). */
		[[nodiscard]] static CORE_API UE_COLD FSipHashKey MakeRandom();
	};

	namespace Core::Private
	{
		[[nodiscard]] UE_FORCEINLINE_HINT uint64 SipRotateLeft(uint64 Value, int32 Shift)
		{
			return (Value << Shift) | (Value >> (64 - Shift));
		}

		UE_FORCEINLINE_HINT void SipRound(uint64& V0, uint64& V1, uint64& V2, uint64& V3)
		{
			V0 += V1;
			V1 = SipRotateLeft(V1, 13);
			V1 ^= V0;
			V0 = SipRotateLeft(V0, 32);
			V2 += V3;
			V3 = SipRotateLeft(V3, 16);
			V3 ^= V2;
			V0 += V3;
			V3 = SipRotateLeft(V3, 21);
			V3 ^= V0;
			V2 += V1;
			V1 = SipRotateLeft(V1, 17);
			V1 ^= V2;
			V2 = SipRotateLeft(V2, 32);
		}
	}

	/**
	 * SipHash-C-D, the keyed pseudorandom function by Aumasson and Bernstein, over Size bytes of Data. Returns the same hash on every platform.
	 * A peer that does not know the key cannot predict the hashes of values it chooses, so hash tables keyed by such values resist collision
	 * flooding. https://www.aumasson.jp/siphash/siphash.pdf
	 */
	template <int32 CompressionRounds, int32 FinalizationRounds>
	[[nodiscard]] UE_FORCEINLINE_HINT uint64 SipHash(const FSipHashKey& Key, const void* Data, uint64 Size)
	{
		static_assert(CompressionRounds > 0 && FinalizationRounds > 0, "SipHash needs at least one round of each kind");
		using Core::Private::SipRound;

		uint64 V0 = Key.K0 ^ 0x736f6d6570736575ull;
		uint64 V1 = Key.K1 ^ 0x646f72616e646f6dull;
		uint64 V2 = Key.K0 ^ 0x6c7967656e657261ull;
		uint64 V3 = Key.K1 ^ 0x7465646279746573ull;

		const uint8* Bytes = static_cast<const uint8*>(Data);
		const uint8* const WordsEnd = Bytes + (Size & ~uint64(7));
		for (; Bytes != WordsEnd; Bytes += 8)
		{
			uint64 Word;
			FMemory::Memcpy(&Word, Bytes, sizeof(Word));
			if constexpr (!PLATFORM_LITTLE_ENDIAN)
			{
				Word = ByteSwap(Word);
			}
			V3 ^= Word;
			for (int32 Index = 0; Index < CompressionRounds; ++Index)
			{
				SipRound(V0, V1, V2, V3);
			}
			V0 ^= Word;
		}

		// The last word holds the remaining bytes and the low byte of the length.
		uint64 Last = Size << 56;
		for (uint64 Index = 0; Index < (Size & 7); ++Index)
		{
			Last |= uint64(Bytes[Index]) << (8 * Index);
		}
		V3 ^= Last;
		for (int32 Index = 0; Index < CompressionRounds; ++Index)
		{
			SipRound(V0, V1, V2, V3);
		}
		V0 ^= Last;

		V2 ^= 0xff;
		for (int32 Index = 0; Index < FinalizationRounds; ++Index)
		{
			SipRound(V0, V1, V2, V3);
		}
		return V0 ^ V1 ^ V2 ^ V3;
	}

	/** SipHash-1-3, the usual choice for hash tables. */
	[[nodiscard]] UE_FORCEINLINE_HINT uint64 SipHash13(const FSipHashKey& Key, const void* Data, uint64 Size)
	{
		return SipHash<1, 3>(Key, Data, Size);
	}

	/** SipHash-2-4, the paper's recommended parameters, for hashes that peers can observe. */
	[[nodiscard]] UE_FORCEINLINE_HINT uint64 SipHash24(const FSipHashKey& Key, const void* Data, uint64 Size)
	{
		return SipHash<2, 4>(Key, Data, Size);
	}
}
