// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/StringBuilder.h"

#include <clocale>
#include <type_traits>

/**
 * Number formatting for the stats HUD.
 * Each function appends the same characters as the printf conversion it names.
 */
namespace UE::StatsHUD
{
	/** Appends Value as the printf conversions %u and %llu do. */
	inline void AppendUnsigned(FStringBuilderBase& Out, uint64 Value)
	{
		TCHAR Digits[20];
		int32 Index = UE_ARRAY_COUNT(Digits);
		do
		{
			Digits[--Index] = static_cast<TCHAR>(TEXT('0') + (Value % 10));
			Value /= 10;
		}
		while (Value != 0);
		Out.Append(Digits + Index, UE_ARRAY_COUNT(Digits) - Index);
	}

	/** Appends Value as the printf conversion %d does. */
	inline void AppendSigned(FStringBuilderBase& Out, int32 Value)
	{
		if (Value < 0)
		{
			Out.AppendChar(TEXT('-'));
			AppendUnsigned(Out, uint64(0) - static_cast<uint64>(static_cast<int64>(Value)));
		}
		else
		{
			AppendUnsigned(Out, static_cast<uint64>(Value));
		}
	}

	/**
	 * Appends Value as the printf conversion %<MinWidth>.<NumDecimals>f does, with integer arithmetic only.
	 * Not handled: negative values, NaN, infinity, 1e9 or more, a value exactly halfway between two results,
	 * and a C locale whose decimal point is not '.'.
	 *
	 * @param NumDecimals 1 or 2.
	 * @return false if nothing was appended. The caller then has to use printf.
	 */
	inline bool TryAppendFixed(FStringBuilderBase& Out, float Value, int32 NumDecimals, int32 MinWidth)
	{
		static_assert(sizeof(float) == sizeof(uint32), "float is expected to be an IEEE 754 single");
		uint32 Bits;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));

		// Rejects 1e9 and above, infinity, NaN and everything with the sign bit set.
		const uint32 BitsOfOneBillion = 0x4E6E6B28;
		if (Bits >= BitsOfOneBillion || (NumDecimals != 1 && NumDecimals != 2))
		{
			return false;
		}

		const char* DecimalPoint = std::localeconv()->decimal_point;
		if (DecimalPoint[0] != '.' || DecimalPoint[1] != '\0')
		{
			return false;
		}

		// Value == Mantissa * 2^Exponent
		const int32 BiasedExponent = static_cast<int32>(Bits >> 23);
		uint64 Mantissa = Bits & 0x007FFFFF;
		int32 Exponent = -149;
		if (BiasedExponent != 0)
		{
			Mantissa |= 0x00800000;
			Exponent = BiasedExponent - 150;
		}

		const uint64 DecimalScale = (NumDecimals == 2) ? 100 : 10;
		// Value * DecimalScale == Product * 2^Exponent, Product < 2^31
		const uint64 Product = Mantissa * DecimalScale;

		uint64 Rounded = 0;
		if (Exponent >= 0)
		{
			// Value < 2^30, so Exponent <= 6
			Rounded = Product << Exponent;
		}
		else if (Exponent >= -31)
		{
			const int32 Shift = -Exponent;
			const uint64 Remainder = Product & ((uint64(1) << Shift) - 1);
			const uint64 Half = uint64(1) << (Shift - 1);
			// printf rounds a halfway value differently in different C runtimes.
			if (Remainder == Half)
			{
				return false;
			}
			Rounded = (Product >> Shift) + ((Remainder > Half) ? 1 : 0);
		}
		// Otherwise the value rounds to 0.

		// At most 12 integer digits, the decimal point and 2 decimals
		TCHAR Chars[32];
		int32 Index = UE_ARRAY_COUNT(Chars);
		for (int32 DecimalIndex = 0; DecimalIndex < NumDecimals; ++DecimalIndex)
		{
			Chars[--Index] = static_cast<TCHAR>(TEXT('0') + (Rounded % 10));
			Rounded /= 10;
		}
		Chars[--Index] = TEXT('.');
		do
		{
			Chars[--Index] = static_cast<TCHAR>(TEXT('0') + (Rounded % 10));
			Rounded /= 10;
		}
		while (Rounded != 0);
		while (UE_ARRAY_COUNT(Chars) - Index < MinWidth && Index > 0)
		{
			Chars[--Index] = TEXT(' ');
		}
		Out.Append(Chars + Index, UE_ARRAY_COUNT(Chars) - Index);
		return true;
	}

	/** Appends Value as Out.Appendf(PrintfFormat, Value) does. PrintfFormat is a literal of the form "%<MinWidth>.<NumDecimals>f". */
	template <typename FormatType, typename ValueType>
	inline void AppendFixed(FStringBuilderBase& Out, const FormatType& PrintfFormat, int32 NumDecimals, int32 MinWidth, ValueType Value)
	{
		static_assert(std::is_same_v<ValueType, float>, "Only float values: a double has too many digits for the integer path.");
		if (!TryAppendFixed(Out, Value, NumDecimals, MinWidth))
		{
			Out.Appendf(PrintfFormat, Value);
		}
	}

	/** Value formatted by PrintfFormat (see AppendFixed) followed by Suffix, written to Out. */
	template <typename FormatType, typename ValueType>
	inline FStringView FixedText(FStringBuilderBase&& Out, const FormatType& PrintfFormat, int32 NumDecimals, int32 MinWidth, ValueType Value, FStringView Suffix)
	{
		AppendFixed(Out, PrintfFormat, NumDecimals, MinWidth, Value);
		Out.Append(Suffix);
		return Out.ToView();
	}
}
