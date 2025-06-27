// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformMath.h"
#include "Math/UnrealPlatformMathSSE4.h"

/**
* Microsoft base implementation of the Math OS functions
**/
struct FMicrosoftPlatformMathBase : public TUnrealPlatformMathSSE4Base<FGenericPlatformMath>
{
#if PLATFORM_ENABLE_VECTORINTRINSICS
	static UE_FORCEINLINE_HINT bool IsNaN( float A ) { return _isnan(A) != 0; }
	static UE_FORCEINLINE_HINT bool IsNaN(double A) { return _isnan(A) != 0; }
	static UE_FORCEINLINE_HINT bool IsFinite( float A ) { return _finite(A) != 0; }
	static UE_FORCEINLINE_HINT bool IsFinite(double A) { return _finite(A) != 0; }

	#pragma intrinsic(_BitScanReverse)

	static inline uint32 FloorLog2(uint32 Value)
	{
		// Use BSR to return the log2 of the integer
		// return 0 if value is 0
		unsigned long BitIndex;
		return _BitScanReverse(&BitIndex, Value) ? BitIndex : 0;
	}

	static inline uint32 FloorLog2NonZero(uint32 Value)
	{
		unsigned long BitIndex = 0;
		_BitScanReverse(&BitIndex, Value);
		return BitIndex;
	}

	static inline constexpr uint8 CountLeadingZeros8(uint8 Value)
	{
		// return 8 if value was 0

		UE_IF_CONSTEVAL
		{
			if (Value == 0)
			{
				return 8;
			}

			uint8 Result = 0;
			for (;;)
			{
				if (Value & 0x80)
				{
					return Result;
				}
				Value <<= 1;
				++Result;
			}
		}
		else
		{
			unsigned long BitIndex;
			_BitScanReverse(&BitIndex, uint32(Value)*2 + 1);
			return uint8(8 - BitIndex);
		}
	}

	static inline constexpr uint32 CountTrailingZeros(uint32 Value)
	{
		// return 32 if value was 0

		UE_IF_CONSTEVAL
		{
			if (Value == 0)
			{
				return 32;
			}

			uint32 Result = 0;
			for (;;)
			{
				if (Value & 1)
				{
					return Result;
				}
				Value >>= 1;
				++Result;
			}
		}
		else
		{
			unsigned long BitIndex;	// 0-based, where the LSB is 0 and MSB is 31
			return _BitScanForward( &BitIndex, Value ) ? BitIndex : 32;
		}
	}

	static inline uint32 CeilLogTwo( uint32 Arg )
	{
		// if Arg is 0, change it to 1 so that we return 0
		Arg = Arg ? Arg : 1;
		return 32 - CountLeadingZeros(Arg - 1);
	}

	static UE_FORCEINLINE_HINT uint32 RoundUpToPowerOfTwo(uint32 Arg)
	{
		return 1u << CeilLogTwo(Arg);
	}

	static UE_FORCEINLINE_HINT uint64 RoundUpToPowerOfTwo64(uint64 Arg)
	{
		return uint64(1) << CeilLogTwo64(Arg);
	}

#if PLATFORM_64BITS

	#pragma intrinsic(_BitScanReverse64)

	static inline uint64 FloorLog2_64(uint64 Value)
	{
		unsigned long BitIndex;
		return _BitScanReverse64(&BitIndex, Value) ? BitIndex : 0;
	}

	static inline uint64 FloorLog2NonZero_64(uint64 Value)
	{
		unsigned long BitIndex = 0;
		_BitScanReverse64(&BitIndex, Value);
		return BitIndex;
	}

	static inline uint64 CeilLogTwo64(uint64 Arg)
	{
		// if Arg is 0, change it to 1 so that we return 0
		Arg = Arg ? Arg : 1;
		return 64 - CountLeadingZeros64(Arg - 1);
	}

	static inline constexpr uint64 CountLeadingZeros64(uint64 Value)
	{
		// return 64 if value if was 0

		UE_IF_CONSTEVAL
		{
			if (Value == 0)
			{
				return 64;
			}

			uint64 Result = 0;
			for (;;)
			{
				if (Value & 0x8000000000000000)
				{
					return Result;
				}
				Value <<= 1;
				++Result;
			}
		}
		else
		{
			//https://godbolt.org/z/Ejh5G4vPK
			unsigned long BitIndex;
			if ( ! _BitScanReverse64(&BitIndex, Value) ) BitIndex = -1;
			return 63 - BitIndex;
		}
	}

	static inline constexpr uint64 CountTrailingZeros64(uint64 Value)
	{
		// return 64 if Value is 0

		UE_IF_CONSTEVAL
		{
			if (Value == 0)
			{
				return 64;
			}

			uint64 Result = 0;
			for (;;)
			{
				if (Value & 1)
				{
					return Result;
				}
				Value >>= 1;
				++Result;
			}
		}
		else
		{
			unsigned long BitIndex;	// 0-based, where the LSB is 0 and MSB is 63
			return _BitScanForward64( &BitIndex, Value ) ? BitIndex : 64;
		}
	}

	static inline constexpr uint32 CountLeadingZeros(uint32 Value)
	{
		// return 32 if value is zero

		UE_IF_CONSTEVAL
		{
			if (Value == 0)
			{
				return 32;
			}

			uint32 Result = 0;
			for (;;)
			{
				if (Value & 0x80000000)
				{
					return Result;
				}
				Value <<= 1;
				++Result;
			}
		}
		else
		{
			unsigned long BitIndex;
			_BitScanReverse64(&BitIndex, uint64(Value)*2 + 1);
			return 32 - BitIndex;
		}
	}

#else // 32-bit

	static inline uint32 CountLeadingZeros(uint32 Value)
	{
		// return 32 if value is zero
		unsigned long BitIndex;
		if ( ! _BitScanReverse(&BitIndex, Value) ) BitIndex = -1;
		return 31 - BitIndex;
	}

#endif

#if PLATFORM_ENABLE_POPCNT_INTRINSIC
	static UE_FORCEINLINE_HINT int32 CountBits(uint64 Bits)
	{
		return _mm_popcnt_u64(Bits);
	}
#endif

#endif
};
