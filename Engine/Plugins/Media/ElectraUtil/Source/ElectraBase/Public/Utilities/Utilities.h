// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <CoreMinimal.h>
#include "Misc/Guid.h"

namespace Electra
{
	// Advance a pointer by a number of bytes.
	template <typename T, typename C>
	T AdvancePointer(T pPointer, C numBytes)
	{
		return(T(UPTRINT(pPointer) + UPTRINT(numBytes)));
	}

	namespace Utils
	{
		template <typename T>
		inline T AbsoluteValue(T Value)
		{
			return Value >= T(0) ? Value : -Value;
		}

		template <typename T>
		inline T Min(T a, T b)
		{
			return a < b ? a : b;
		}

		template <typename T>
		inline T Max(T a, T b)
		{
			return a > b ? a : b;
		}

		inline uint32 BitReverse32(uint32 InValue)
		{
			uint32 rev = 0;
			for(int32 i=0; i<32; ++i)
			{
				rev = (rev << 1) | (InValue & 1);
				InValue >>= 1;
			}
			return rev;
		}

		inline uint16 EndianSwap(uint16 value)
		{ 
			return (value >> 8) | (value << 8);
		}
		inline int16 EndianSwap(int16 value)
		{
			return int16(EndianSwap(uint16(value)));
		}
		inline uint32 EndianSwap(uint32 value)
		{ 
			return (value << 24) | ((value & 0xff00) << 8) | ((value >> 8) & 0xff00) | (value >> 24);
		}
		inline int32 EndianSwap(int32 value)
		{ 
			return int32(EndianSwap(uint32(value)));
		}
		inline uint64 EndianSwap(uint64 value)
		{ 
			return (uint64(EndianSwap(uint32(value & 0xffffffffU))) << 32) | uint64(EndianSwap(uint32(value >> 32)));
		}
		inline int64 EndianSwap(int64 value)
		{
			return int64(EndianSwap(uint64(value)));
		}

		inline constexpr uint32 Make4CC(const uint8 A, const uint8 B, const uint8 C, const uint8 D)
		{
			return (static_cast<uint32>(A) << 24) | (static_cast<uint32>(B) << 16) | (static_cast<uint32>(C) << 8) | static_cast<uint32>(D);
		}

		/**
		 * Creates a version 7 UUID as defined by IETF RFC 9562 and returns it in the
		 * canonical lowercase 8-4-4-4-12 form.
		 */
		inline FString GenerateUUIDV7()
		{
			// Milliseconds since the Unix epoch.
			const int64 UnixEpochTicks = FDateTime(1970, 1, 1).GetTicks();
			const int64 TicksSinceEpoch = FDateTime::UtcNow().GetTicks() - UnixEpochTicks;
			const uint64 UnixTimeMs = static_cast<uint64>(TicksSinceEpoch / ETimespan::TicksPerMillisecond) & 0x0000ffffffffffffULL;
			// Get a new GUID from which we take the randomness we need.
			const FGuid Random = FGuid::NewGuid();
			const uint32 RandA = Random.C & 0x00000fffU; // 12 bits
			const uint64 RandB = ((static_cast<uint64>(Random.A) << 32) | Random.D) & 0x3fffffffffffffffULL; // 62 bits
			return FString::Printf(TEXT("%08x-%04x-%04x-%04x-%012llx"),
				static_cast<uint32>(UnixTimeMs >> 16),											// unix_ts_ms[47:16]
				static_cast<uint32>(UnixTimeMs & 0xffff),										// unix_ts_ms[15:0]
				static_cast<uint32>(0x7000 | RandA),											// ver | rand_a
				static_cast<uint32>(0x8000 | ((RandB >> 48) & 0x3fff)),							// var | rand_b[61:48]
				static_cast<unsigned long long>(RandB & 0x0000ffffffffffffULL));				// rand_b[47:0]
		}

	} // namespace Utils
} // namespace Electra
