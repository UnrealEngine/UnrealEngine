// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModel/DecimalConversion.h"

#include "HAL/PlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"


namespace UE::TextureSynthesis::LinearModel
{
namespace DecimalConversionPrivate
{
/** The number of decimal digits that are kept; a longer number keeps these and one more digit that stands for the rest. */
constexpr int32 MaxKeptDigits = 800;

/**
 * Limbs of the big integers. The largest one holds the 801 digits (2,661 bits) or 5^1,124 shifted by the 57 bits of the
 * quotient, which are 2,720 bits at most.
 */
constexpr int32 MaxLimbs = 96;

/** The parameters of a binary floating-point type. */
struct FFloatTraits
{
	/** The bits of the significand, with the leading one. */
	int32 Precision;

	/** The exponent of the unit in the last place of the smallest subnormal. */
	int32 MinUnitExponent;

	int32 ExponentBias;

	/** The exponent field of infinity and nan, which no finite result reaches. */
	uint32 InfinityExponentField;

	/** The largest and the smallest decimal magnitude (the value is in [10^(Magnitude - 1), 10^Magnitude)) that can round to a finite non-zero value. */
	int32 MaxMagnitude;
	int32 MinMagnitude;
};

constexpr FFloatTraits DoubleTraits = {53, -1074, 1023, 2047, 309, -323};
constexpr FFloatTraits FloatTraits = {24, -149, 127, 255, 39, -45};

bool IsDigit(ANSICHAR Character)
{
	return Character >= '0' && Character <= '9';
}

/** The value of a hexadecimal digit, -1 for any other character. */
int32 HexDigitValue(ANSICHAR Character)
{
	if (Character >= '0' && Character <= '9')
	{
		return Character - '0';
	}
	if (Character >= 'a' && Character <= 'f')
	{
		return Character - 'a' + 10;
	}
	if (Character >= 'A' && Character <= 'F')
	{
		return Character - 'A' + 10;
	}
	return -1;
}

int32 BitLength(uint64 Value)
{
	return 64 - static_cast<int32>(FPlatformMath::CountLeadingZeros64(Value));
}

/** The 128-bit product of two 64-bit values. */
void MultiplyWide(uint64 A, uint64 B, uint64& OutHigh, uint64& OutLow)
{
	const uint64 ALow = A & 0xFFFFFFFFull;
	const uint64 AHigh = A >> 32;
	const uint64 BLow = B & 0xFFFFFFFFull;
	const uint64 BHigh = B >> 32;
	const uint64 LowLow = ALow * BLow;
	const uint64 HighLow = AHigh * BLow + (LowLow >> 32);
	const uint64 LowHigh = ALow * BHigh + (HighLow & 0xFFFFFFFFull);
	OutHigh = AHigh * BHigh + (HighLow >> 32) + (LowHigh >> 32);
	OutLow = (LowHigh << 32) | (LowLow & 0xFFFFFFFFull);
}

/**
 * The quotient of the 128-bit value (High, Low) and Divisor, with the remainder. High must be less than Divisor, so
 * that the quotient has 64 bits (Hacker's Delight, divlu, with 32-bit digits).
 */
uint64 DivideWide(uint64 High, uint64 Low, uint64 Divisor, uint64& OutRemainder)
{
	constexpr uint64 Base = 1ull << 32;
	const int32 Shift = static_cast<int32>(FPlatformMath::CountLeadingZeros64(Divisor));
	const uint64 V = Divisor << Shift;
	const uint64 VHigh = V >> 32;
	const uint64 VLow = V & 0xFFFFFFFFull;
	const uint64 N32 = Shift == 0 ? High : (High << Shift) | (Low >> (64 - Shift));
	const uint64 N10 = Low << Shift;
	const uint64 NHigh = N10 >> 32;
	const uint64 NLow = N10 & 0xFFFFFFFFull;

	uint64 Q1 = N32 / VHigh;
	uint64 RHat = N32 - Q1 * VHigh;
	while (Q1 >= Base || Q1 * VLow > Base * RHat + NHigh)
	{
		--Q1;
		RHat += VHigh;
		if (RHat >= Base)
		{
			break;
		}
	}
	const uint64 N21 = N32 * Base + NHigh - Q1 * V;

	uint64 Q0 = N21 / VHigh;
	RHat = N21 - Q0 * VHigh;
	while (Q0 >= Base || Q0 * VLow > Base * RHat + NLow)
	{
		--Q0;
		RHat += VHigh;
		if (RHat >= Base)
		{
			break;
		}
	}
	OutRemainder = (N21 * Base + NLow - Q0 * V) >> Shift;
	return Q1 * Base + Q0;
}

/** 5^Exponent for an Exponent up to 27, the largest power of five below 2^64. */
uint64 PowerOfFive(int32 Exponent)
{
	uint64 Result = 1;
	for (int32 Step = 0; Step < Exponent; ++Step)
	{
		Result *= 5;
	}
	return Result;
}

constexpr int32 MaxWordPowerOfFive = 27;

/** An unsigned big integer of 32-bit limbs, least significant first, without leading zero limbs. */
struct FBigNumber
{
	uint32 Limbs[MaxLimbs];
	int32 Count = 0;

	void SetUInt64(uint64 Value)
	{
		Limbs[0] = static_cast<uint32>(Value);
		Limbs[1] = static_cast<uint32>(Value >> 32);
		Count = Limbs[1] != 0 ? 2 : (Limbs[0] != 0 ? 1 : 0);
	}

	bool IsZero() const
	{
		return Count == 0;
	}

	void MulAdd(uint32 Factor, uint32 Addend)
	{
		uint64 Carry = Addend;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const uint64 Product = static_cast<uint64>(Limbs[Index]) * Factor + Carry;
			Limbs[Index] = static_cast<uint32>(Product);
			Carry = Product >> 32;
		}
		if (Carry != 0)
		{
			check(Count < MaxLimbs);
			Limbs[Count++] = static_cast<uint32>(Carry);
		}
	}

	/** Multiplies by 5^Exponent. */
	void MulPow5(int32 Exponent)
	{
		constexpr int32 DigitsPerStep = 13;
		constexpr uint32 Pow5OfStep = 1220703125u; // 5^13, the largest power of five below 2^32
		for (; Exponent >= DigitsPerStep; Exponent -= DigitsPerStep)
		{
			MulAdd(Pow5OfStep, 0);
		}
		uint32 Rest = 1;
		for (int32 Step = 0; Step < Exponent; ++Step)
		{
			Rest *= 5;
		}
		if (Rest != 1)
		{
			MulAdd(Rest, 0);
		}
	}

	int32 BitLength() const
	{
		return Count == 0 ? 0 : (Count - 1) * 32 + DecimalConversionPrivate::BitLength(Limbs[Count - 1]);
	}

	void ShiftLeft(int32 Bits)
	{
		if (Count == 0 || Bits == 0)
		{
			return;
		}
		const int32 LimbShift = Bits / 32;
		const int32 BitShift = Bits % 32;
		check(Count + LimbShift + 1 <= MaxLimbs);
		if (BitShift == 0)
		{
			for (int32 Index = Count - 1; Index >= 0; --Index)
			{
				Limbs[Index + LimbShift] = Limbs[Index];
			}
		}
		else
		{
			Limbs[Count + LimbShift] = Limbs[Count - 1] >> (32 - BitShift);
			for (int32 Index = Count - 1; Index > 0; --Index)
			{
				Limbs[Index + LimbShift] = (Limbs[Index] << BitShift) | (Limbs[Index - 1] >> (32 - BitShift));
			}
			Limbs[LimbShift] = Limbs[0] << BitShift;
		}
		for (int32 Index = 0; Index < LimbShift; ++Index)
		{
			Limbs[Index] = 0;
		}
		Count += LimbShift + (BitShift != 0 && Limbs[Count + LimbShift] != 0 ? 1 : 0);
	}

	void ShiftRightOne()
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const uint32 High = Index + 1 < Count ? Limbs[Index + 1] : 0;
			Limbs[Index] = (Limbs[Index] >> 1) | (High << 31);
		}
		if (Count > 0 && Limbs[Count - 1] == 0)
		{
			--Count;
		}
	}

	/** -1, 0 or 1 for this less than, equal to or greater than Other. */
	int32 Compare(const FBigNumber& Other) const
	{
		if (Count != Other.Count)
		{
			return Count < Other.Count ? -1 : 1;
		}
		for (int32 Index = Count - 1; Index >= 0; --Index)
		{
			if (Limbs[Index] != Other.Limbs[Index])
			{
				return Limbs[Index] < Other.Limbs[Index] ? -1 : 1;
			}
		}
		return 0;
	}

	/** Subtracts Other, which must not be greater. */
	void Subtract(const FBigNumber& Other)
	{
		int64 Borrow = 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			int64 Difference = static_cast<int64>(Limbs[Index]) - Borrow - (Index < Other.Count ? static_cast<int64>(Other.Limbs[Index]) : 0);
			Borrow = Difference < 0 ? 1 : 0;
			Limbs[Index] = static_cast<uint32>(Difference);
		}
		while (Count > 0 && Limbs[Count - 1] == 0)
		{
			--Count;
		}
	}

	/** The 64 most significant bits (all the bits when there are fewer), and whether any lower bit is set. */
	uint64 TopBits(bool& bOutLowerBitsSet) const
	{
		bOutLowerBitsSet = false;
		const int32 Length = BitLength();
		if (Length <= 64)
		{
			return Count == 0 ? 0 : (static_cast<uint64>(Count > 1 ? Limbs[1] : 0) << 32) | Limbs[0];
		}

		const int32 LowBits = Length - 64;
		const int32 LowLimb = LowBits / 32;
		const int32 LowShift = LowBits % 32;
		for (int32 Index = 0; Index < LowLimb && !bOutLowerBitsSet; ++Index)
		{
			bOutLowerBitsSet = Limbs[Index] != 0;
		}
		if (LowShift != 0)
		{
			bOutLowerBitsSet |= (Limbs[LowLimb] & ((1u << LowShift) - 1)) != 0;
		}

		// The window spans three limbs when it does not start on a limb boundary.
		const uint64 Low = (static_cast<uint64>(Limbs[LowLimb + 1]) << 32) | Limbs[LowLimb];
		const uint64 High = LowLimb + 2 < Count ? Limbs[LowLimb + 2] : 0;
		return LowShift == 0 ? Low : (Low >> LowShift) | (High << (64 - LowShift));
	}
};

/**
 * Rounds Q * 2^Exponent (plus a positive amount below the last bit of Q, if bSticky) to the nearest value of the type,
 * ties to even, and packs the bits. False when the value is zero or beyond the largest finite value.
 */
bool RoundToBinary(uint64 Q, int32 Exponent, bool bSticky, const FFloatTraits& Traits, uint64& OutBits)
{
	const int32 QLength = BitLength(Q);
	const int32 Unit = FMath::Max(Exponent + QLength - Traits.Precision, Traits.MinUnitExponent);
	const int32 Shift = Unit - Exponent;
	uint64 Significand = Q;
	int32 SignificandUnit = Exponent;
	if (Shift > 0)
	{
		bool bRoundUp = false;
		if (Shift > 64)
		{
			Significand = 0;
		}
		else if (Shift == 64)
		{
			Significand = 0;
			bRoundUp = (Q >> 63) != 0 && ((Q & 0x7FFFFFFFFFFFFFFFull) != 0 || bSticky);
		}
		else
		{
			Significand = Q >> Shift;
			const bool bHalf = ((Q >> (Shift - 1)) & 1) != 0;
			const bool bBelowHalf = (Q & ((1ull << (Shift - 1)) - 1)) != 0 || bSticky;
			bRoundUp = bHalf && (bBelowHalf || (Significand & 1) != 0);
		}
		Significand += bRoundUp ? 1 : 0;
		SignificandUnit = Unit;
	}
	if (Significand == 0)
	{
		return false;
	}
	if (BitLength(Significand) > Traits.Precision)
	{
		// The rounding carried into a new bit: the value is a power of two.
		Significand >>= 1;
		++SignificandUnit;
	}
	const int32 NormalizeShift = FMath::Min(Traits.Precision - BitLength(Significand), SignificandUnit - Traits.MinUnitExponent);
	if (NormalizeShift > 0)
	{
		Significand <<= NormalizeShift;
		SignificandUnit -= NormalizeShift;
	}
	if (BitLength(Significand) < Traits.Precision)
	{
		// Subnormal: the exponent field is zero and the fraction is the significand.
		OutBits = Significand;
		return true;
	}
	const int32 ExponentField = SignificandUnit + Traits.Precision - 1 + Traits.ExponentBias;
	if (ExponentField >= static_cast<int32>(Traits.InfinityExponentField))
	{
		return false;
	}
	const uint64 FractionMask = (1ull << (Traits.Precision - 1)) - 1;
	OutBits = (static_cast<uint64>(ExponentField) << (Traits.Precision - 1)) | (Significand & FractionMask);
	return true;
}

/**
 * Converts the decimal number Digits * 10^Exponent10, with the digits most significant first and the first digit not zero.
 * False when the value is zero or beyond the largest finite value.
 */
bool DecimalToBinary(const uint8* Digits, int32 DigitCount, int32 Exponent10, const FFloatTraits& Traits, uint64& OutBits)
{
	if (DigitCount <= 19)
	{
		uint64 Word = 0;
		for (int32 Index = 0; Index < DigitCount; ++Index)
		{
			Word = Word * 10 + Digits[Index];
		}
		// Both the word and the power of ten are exact in the type: one correctly rounded operation gives the result.
		if (Traits.Precision == 53 && Word <= (1ull << 53) && Exponent10 >= -22 && Exponent10 <= 22)
		{
			static const double PowersOfTen[23] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
			const double Value = Exponent10 < 0 ? static_cast<double>(Word) / PowersOfTen[-Exponent10] : static_cast<double>(Word) * PowersOfTen[Exponent10];
			FMemory::Memcpy(&OutBits, &Value, sizeof(Value));
			return true;
		}
		if (Traits.Precision == 24 && Word <= (1ull << 24) && Exponent10 >= -10 && Exponent10 <= 10)
		{
			static const float PowersOfTen[11] = {1e0f, 1e1f, 1e2f, 1e3f, 1e4f, 1e5f, 1e6f, 1e7f, 1e8f, 1e9f, 1e10f};
			const float Value = Exponent10 < 0 ? static_cast<float>(Word) / PowersOfTen[-Exponent10] : static_cast<float>(Word) * PowersOfTen[Exponent10];
			uint32 FloatBits = 0;
			FMemory::Memcpy(&FloatBits, &Value, sizeof(Value));
			OutBits = FloatBits;
			return true;
		}
		if (Exponent10 >= 0 && Exponent10 <= MaxWordPowerOfFive)
		{
			// The value is the 128-bit integer Word * 5^E, times 2^E.
			uint64 High = 0;
			uint64 Low = 0;
			MultiplyWide(Word, PowerOfFive(Exponent10), High, Low);
			if (High == 0)
			{
				return RoundToBinary(Low, Exponent10, false, Traits, OutBits);
			}
			const int32 Lead = static_cast<int32>(FPlatformMath::CountLeadingZeros64(High));
			const uint64 Top = Lead == 0 ? High : (High << Lead) | (Low >> (64 - Lead));
			return RoundToBinary(Top, Exponent10 + 64 - Lead, (Low << Lead) != 0, Traits, OutBits);
		}
		if (Exponent10 < 0 && Exponent10 >= -MaxWordPowerOfFive)
		{
			// The value is Word / (5^F * 2^F). Divide Word * 2^SA by 5^F * 2^SB, so that the quotient has Precision + 3 or + 4 bits.
			const int32 FractionDigits = -Exponent10;
			uint64 Divisor = PowerOfFive(FractionDigits);
			const int32 Delta = Traits.Precision + 3 - (BitLength(Word) - BitLength(Divisor));
			const int32 ShiftDividend = Delta > 0 ? Delta : 0;
			const int32 ShiftDivisor = Delta < 0 ? -Delta : 0;
			Divisor <<= ShiftDivisor;
			uint64 High = 0;
			uint64 Low = Word;
			if (ShiftDividend >= 64)
			{
				High = Word << (ShiftDividend - 64);
				Low = 0;
			}
			else if (ShiftDividend > 0)
			{
				High = Word >> (64 - ShiftDividend);
				Low = Word << ShiftDividend;
			}
			uint64 Remainder = 0;
			const uint64 Quotient = DivideWide(High, Low, Divisor, Remainder);
			return RoundToBinary(Quotient, ShiftDivisor - ShiftDividend - FractionDigits, Remainder != 0, Traits, OutBits);
		}
	}

	FBigNumber Number;
	Number.SetUInt64(0);
	for (int32 Index = 0; Index < DigitCount;)
	{
		uint32 Chunk = 0;
		uint32 Scale = 1;
		for (int32 InChunk = 0; InChunk < 9 && Index < DigitCount; ++InChunk, ++Index)
		{
			Chunk = Chunk * 10 + Digits[Index];
			Scale *= 10;
		}
		Number.MulAdd(Scale, Chunk);
	}

	if (Exponent10 >= 0)
	{
		// The value is the integer Number * 5^E * 2^E.
		Number.MulPow5(Exponent10);
		bool bLowerBitsSet = false;
		const uint64 Top = Number.TopBits(bLowerBitsSet);
		const int32 Length = Number.BitLength();
		return RoundToBinary(Top, (Length > 64 ? Length - 64 : 0) + Exponent10, bLowerBitsSet, Traits, OutBits);
	}

	// The value is Number / (5^F * 2^F). The quotient of Number * 2^SA and 5^F * 2^SB has Precision + 3 or + 4 bits: the
	// significand, a rounding bit, a bit below it, and a bit that tells them from a quotient one bit shorter.
	const int32 FractionDigits = -Exponent10;
	FBigNumber Divisor;
	Divisor.SetUInt64(1);
	Divisor.MulPow5(FractionDigits);
	const int32 QuotientBits = Traits.Precision + 3;
	const int32 Delta = QuotientBits - (Number.BitLength() - Divisor.BitLength());
	Number.ShiftLeft(Delta > 0 ? Delta : 0);
	Divisor.ShiftLeft(Delta < 0 ? -Delta : 0);
	FBigNumber Scaled = Divisor;
	Scaled.ShiftLeft(QuotientBits);
	uint64 Quotient = 0;
	for (int32 Bit = QuotientBits; Bit >= 0; --Bit)
	{
		if (Number.Compare(Scaled) >= 0)
		{
			Number.Subtract(Scaled);
			Quotient |= 1ull << Bit;
		}
		Scaled.ShiftRightOne();
	}
	return RoundToBinary(Quotient, (Delta < 0 ? -Delta : 0) - (Delta > 0 ? Delta : 0) - FractionDigits, !Number.IsZero(), Traits, OutBits);
}

FParseResult ParseDecimal(const ANSICHAR* Begin, const ANSICHAR* End, const FFloatTraits& Traits, uint64& OutBits)
{
	const ANSICHAR* Cursor = Begin;
	bool bNegative = false;
	if (Cursor < End && *Cursor == '-')
	{
		bNegative = true;
		++Cursor;
	}

	uint8 Digits[MaxKeptDigits + 1];
	int32 DigitCount = 0;
	int32 Exponent10 = 0;
	bool bDroppedDigit = false;
	bool bAnyDigit = false;
	bool bSeenPoint = false;
	for (; Cursor < End; ++Cursor)
	{
		const ANSICHAR Character = *Cursor;
		if (Character == '.' && !bSeenPoint)
		{
			bSeenPoint = true;
			continue;
		}
		if (!IsDigit(Character))
		{
			break;
		}
		bAnyDigit = true;
		if (DigitCount == 0 && Character == '0')
		{
			// A leading zero only moves the point when it is a fraction digit.
			Exponent10 -= bSeenPoint ? 1 : 0;
		}
		else if (DigitCount < MaxKeptDigits)
		{
			Digits[DigitCount++] = static_cast<uint8>(Character - '0');
			Exponent10 -= bSeenPoint ? 1 : 0;
		}
		else
		{
			bDroppedDigit |= Character != '0';
			Exponent10 += bSeenPoint ? 0 : 1;
		}
	}
	if (!bAnyDigit)
	{
		return {Begin, EParseStatus::Invalid};
	}

	// An exponent without a digit is not part of the number.
	if (Cursor < End && (*Cursor == 'e' || *Cursor == 'E'))
	{
		const ANSICHAR* ExponentCursor = Cursor + 1;
		bool bNegativeExponent = false;
		if (ExponentCursor < End && (*ExponentCursor == '+' || *ExponentCursor == '-'))
		{
			bNegativeExponent = *ExponentCursor == '-';
			++ExponentCursor;
		}
		if (ExponentCursor < End && IsDigit(*ExponentCursor))
		{
			int32 ExponentValue = 0;
			for (; ExponentCursor < End && IsDigit(*ExponentCursor); ++ExponentCursor)
			{
				// Far beyond what any magnitude check below accepts; this only keeps the sum from overflowing.
				ExponentValue = FMath::Min(ExponentValue * 10 + (*ExponentCursor - '0'), 100000);
			}
			Exponent10 += bNegativeExponent ? -ExponentValue : ExponentValue;
			Cursor = ExponentCursor;
		}
	}

	const uint64 SignBit = bNegative ? (Traits.Precision == 53 ? 1ull << 63 : 1ull << 31) : 0;
	if (bDroppedDigit)
	{
		// A digit that stands for the dropped ones: it is below half a unit of the last kept digit, and no rounding boundary
		// of the type has so many digits.
		Digits[DigitCount++] = 1;
		--Exponent10;
	}
	else
	{
		while (DigitCount > 0 && Digits[DigitCount - 1] == 0)
		{
			--DigitCount;
			++Exponent10;
		}
	}
	if (DigitCount == 0)
	{
		OutBits = SignBit;
		return {Cursor, EParseStatus::Ok};
	}

	const int32 Magnitude = DigitCount + Exponent10;
	if (Magnitude > Traits.MaxMagnitude || Magnitude < Traits.MinMagnitude || !DecimalToBinary(Digits, DigitCount, Exponent10, Traits, OutBits))
	{
		return {Cursor, EParseStatus::OutOfRange};
	}
	OutBits |= SignBit;
	return {Cursor, EParseStatus::Ok};
}

FParseResult ParseHexadecimal(const ANSICHAR* Begin, const ANSICHAR* End, const FFloatTraits& Traits, uint64& OutBits)
{
	const ANSICHAR* Cursor = Begin;
	bool bNegative = false;
	if (Cursor < End && *Cursor == '-')
	{
		bNegative = true;
		++Cursor;
	}

	uint64 Significand = 0;
	int32 Exponent2 = 0;
	bool bDroppedDigit = false;
	bool bAnyDigit = false;
	bool bSeenPoint = false;
	for (; Cursor < End; ++Cursor)
	{
		if (*Cursor == '.' && !bSeenPoint)
		{
			bSeenPoint = true;
			continue;
		}
		const int32 Digit = HexDigitValue(*Cursor);
		if (Digit < 0)
		{
			break;
		}
		bAnyDigit = true;
		if (Significand < (1ull << 60))
		{
			Significand = Significand * 16 + static_cast<uint64>(Digit);
			Exponent2 -= bSeenPoint ? 4 : 0;
		}
		else
		{
			bDroppedDigit |= Digit != 0;
			Exponent2 += bSeenPoint ? 0 : 4;
		}
	}
	if (!bAnyDigit)
	{
		return {Begin, EParseStatus::Invalid};
	}

	if (Cursor < End && (*Cursor == 'p' || *Cursor == 'P'))
	{
		const ANSICHAR* ExponentCursor = Cursor + 1;
		bool bNegativeExponent = false;
		if (ExponentCursor < End && (*ExponentCursor == '+' || *ExponentCursor == '-'))
		{
			bNegativeExponent = *ExponentCursor == '-';
			++ExponentCursor;
		}
		if (ExponentCursor < End && IsDigit(*ExponentCursor))
		{
			int32 ExponentValue = 0;
			for (; ExponentCursor < End && IsDigit(*ExponentCursor); ++ExponentCursor)
			{
				ExponentValue = FMath::Min(ExponentValue * 10 + (*ExponentCursor - '0'), 100000);
			}
			Exponent2 += bNegativeExponent ? -ExponentValue : ExponentValue;
			Cursor = ExponentCursor;
		}
	}

	const uint64 SignBit = bNegative ? (Traits.Precision == 53 ? 1ull << 63 : 1ull << 31) : 0;
	if (Significand == 0)
	{
		OutBits = SignBit;
		return {Cursor, EParseStatus::Ok};
	}
	if (!RoundToBinary(Significand, Exponent2, bDroppedDigit, Traits, OutBits))
	{
		return {Cursor, EParseStatus::OutOfRange};
	}
	OutBits |= SignBit;
	return {Cursor, EParseStatus::Ok};
}
} // namespace DecimalConversionPrivate

FParseResult ParseInt64(const ANSICHAR* Begin, const ANSICHAR* End, int64& OutValue)
{
	const ANSICHAR* Cursor = Begin;
	const bool bNegative = Cursor < End && *Cursor == '-';
	Cursor += bNegative ? 1 : 0;
	if (Cursor == End || !DecimalConversionPrivate::IsDigit(*Cursor))
	{
		return {Begin, EParseStatus::Invalid};
	}

	// The magnitude of the most negative value is one more than the largest value.
	const uint64 Limit = bNegative ? (1ull << 63) : (1ull << 63) - 1;
	uint64 Magnitude = 0;
	bool bOverflow = false;
	for (; Cursor < End && DecimalConversionPrivate::IsDigit(*Cursor); ++Cursor)
	{
		const uint64 Digit = static_cast<uint64>(*Cursor - '0');
		if (Magnitude > (Limit - Digit) / 10)
		{
			bOverflow = true;
		}
		else
		{
			Magnitude = Magnitude * 10 + Digit;
		}
	}
	if (bOverflow)
	{
		return {Cursor, EParseStatus::OutOfRange};
	}
	OutValue = bNegative ? static_cast<int64>(0 - Magnitude) : static_cast<int64>(Magnitude);
	return {Cursor, EParseStatus::Ok};
}

FParseResult ParseDouble(const ANSICHAR* Begin, const ANSICHAR* End, EFloatTextFormat Format, double& OutValue)
{
	uint64 Bits = 0;
	const FParseResult Result = Format == EFloatTextFormat::Decimal
		? DecimalConversionPrivate::ParseDecimal(Begin, End, DecimalConversionPrivate::DoubleTraits, Bits)
		: DecimalConversionPrivate::ParseHexadecimal(Begin, End, DecimalConversionPrivate::DoubleTraits, Bits);
	if (Result.IsOk())
	{
		FMemory::Memcpy(&OutValue, &Bits, sizeof(OutValue));
	}
	return Result;
}

FParseResult ParseFloat(const ANSICHAR* Begin, const ANSICHAR* End, EFloatTextFormat Format, float& OutValue)
{
	uint64 Bits = 0;
	const FParseResult Result = Format == EFloatTextFormat::Decimal
		? DecimalConversionPrivate::ParseDecimal(Begin, End, DecimalConversionPrivate::FloatTraits, Bits)
		: DecimalConversionPrivate::ParseHexadecimal(Begin, End, DecimalConversionPrivate::FloatTraits, Bits);
	if (Result.IsOk())
	{
		const uint32 FloatBits = static_cast<uint32>(Bits);
		FMemory::Memcpy(&OutValue, &FloatBits, sizeof(OutValue));
	}
	return Result;
}
} // namespace UE::TextureSynthesis::LinearModel
