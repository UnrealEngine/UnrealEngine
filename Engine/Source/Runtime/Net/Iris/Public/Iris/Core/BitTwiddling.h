// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/UnsignedIntegral.h"
#include "HAL/PlatformMath.h"
#include "Traits/IntType.h"

#include <type_traits>

namespace UE::Net
{

/**
 * GetBitsNeeded returns the number of bits needed to serialize the value and be able to deserialize it to the
 * original value. For signed integers this means there always need to be room for the sign bit. On the
 * receiving side the most significant bit received will be propagated to all higher bits. For unsigned values
 * no consideration needs to be taken for sign.
 *
 * Examples: 
 * int(-1) will return 1
 * int(0) will return 1
 * int(1) will return 2
 * unsigned(0) will return 0
 * unsigned(1) will return 1
 *
 * @param Value An integer value.
 * @return The number of bits needed to be able to properly reconstruct the value.
 *         For signed integers a sign bit is assumed to be propagated to all higher bits.
 */
template<typename T>
constexpr uint32 GetBitsNeeded(const T Value)
{
	static_assert(sizeof(T) <= 4U || sizeof(T) == 8U, "GetBitsNeeded only supports 8, 16, 32 and 64-bit types");

	if constexpr (std::is_signed_v<T>)
	{
		/* The algorithm for signed integers works as described below.
		 *
		 * 1. Replicate the sign bit to the right, by assuming right - shift on signed integers propagates the sign - bit.
		 *    This will create a bit pattern consisting of all ones for negative numbersand all zeros for positive numbers.
		 * 2. Exclusive - or the bit - pattern with the original value.This will do nothing for positive numbers, but for
		 *    negative this will clear out all the top bits that were set to 1 and then set the most significant zero bit to 1.
		 * 3. The resulting value from step 2 makes it possible to find the most significant bit set apart from sign - bits that
		 *    can easily be derived from the bit above.The number of bits needed can now be calculated as 1 for the sign
		 *    plus the number of bits in the type minus how many zero bits in the value after the most significant set bit.
		 */
		if constexpr (sizeof(T) <= 4U)
		{
			typedef typename TUnsignedIntType<sizeof(T)>::Type SmallUnsignedType;

			const uint32 MassagedValue = uint32(SmallUnsignedType(T(Value ^ (Value >> (sizeof(T)*8 - 1U)))));
			return 33U - static_cast<uint32>(FPlatformMath::CountLeadingZeros(MassagedValue));
		}
		else
		{
			const uint64 MassagedValue = uint64(Value ^ (Value >> 63U));
			return 65U - static_cast<uint32>(FPlatformMath::CountLeadingZeros64(MassagedValue));
		}
	}
	else
	{
		if constexpr (sizeof(T) <= 4U)
		{
			return 32U - static_cast<uint32>(FPlatformMath::CountLeadingZeros(uint32(Value)));
		}
		else
		{
			return 64U - static_cast<uint32>(FPlatformMath::CountLeadingZeros64(Value));
		}
	}
}

/**
 * GetBitsNeededForRange returns the number of bits needed to represent any value in the 
 * range [LowerBound, UpperBound]. This number is calculated as the number of bits needed
 * to express Value - LowerBound treated as an unsigned value.
 * @param LowerBound The lowest integer value in the range.
 * @param UpperBound The highest value in the range.
 * @return The number of bits needed to represent any value in the range, assuming user always knows 
 * @note It is assumed UpperBound >= LowerBound.
 */
template<typename T>
constexpr uint32 GetBitsNeededForRange(const T LowerBound, const T UpperBound)
{
	static_assert(sizeof(T) <= 4U || sizeof(T) == 8U, "GetBitsNeededForRange only supports 8, 16, 32 and 64-bit types");

	if constexpr (sizeof(T) <= 4U)
	{
		uint32 Range = 0U;
		if constexpr (std::is_signed_v<T>)
		{
			using UnsignedType = typename TUnsignedIntType<sizeof(T)>::Type;
			Range = uint32(UnsignedType(UnsignedType(UpperBound) - UnsignedType(LowerBound)));
		}
		else
		{
			Range = uint32(UpperBound) - uint32(LowerBound);
		}
		return 32U - static_cast<uint32>(FPlatformMath::CountLeadingZeros(Range));
	}
	else
	{
		const uint64 Range = uint64(UpperBound) - uint64(LowerBound);
		return 64U - static_cast<uint32>(FPlatformMath::CountLeadingZeros64(Range));
	}
}

/** GetLeastSignificantBit returns the least significant bit set in Value, or 0 if none is set. */
template<UE::CUnsignedIntegral T>
constexpr T GetLeastSignificantBit(const T Value)
{
	using SignedT = typename TSignedIntType<sizeof(T)>::Type;
	const T LeastSignificantBit = Value & T(-SignedT(Value));
	return LeastSignificantBit;
}

/** Return the largest unsigned value that can be stored in BitCount numbers of bits. */
constexpr inline uint64 LargestBitValueForBits(uint64 BitCount)
{
	if (BitCount == 0)
	{
		return 0ULL;
	}

	if (BitCount > 64)
	{
		return ~0ULL;
	}

	return ~0ULL >> (64 - BitCount);
}

}

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/EnableIf.h"
#include "Templates/IsSigned_DeprecatedIncludeOrder.h"
#endif
