// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API TEXTURESYNTHESISCORE_API

namespace UE::TextureSynthesis::LinearModel
{
/** The outcome of a text conversion, with the meaning of the status codes of std::from_chars. */
enum class EParseStatus : uint8
{
	/** The text starts with a number, and the value is set. */
	Ok,

	/** The text does not start with a number. */
	Invalid,

	/** The number is syntactically valid, but its value is outside the range of the type: it overflows, or it rounds to zero from non-zero digits. */
	OutOfRange,
};

/** The grammar of a floating-point number. */
enum class EFloatTextFormat : uint8
{
	/** [-] digits [. digits] [(e|E) [+|-] digits], or a fraction without leading digits. No inf and no nan. */
	Decimal,

	/** [-] hexadecimal digits [. hexadecimal digits] [(p|P) [+|-] decimal digits], without a 0x prefix. */
	Hexadecimal,
};

struct FParseResult
{
	/** The first character after the number; Begin when the status is Invalid. */
	const ANSICHAR* End = nullptr;
	EParseStatus Status = EParseStatus::Invalid;

	bool IsOk() const
	{
		return Status == EParseStatus::Ok;
	}
};

/**
 * Locale-independent number conversion for the model parameters, correctly rounded (round to nearest, ties to even) and
 * free of the C++ <charconv> floating-point overloads, which not every standard library of the UE platforms provides. For
 * every input they give the status, the end and the bits of std::from_chars (a subnormal result is returned, not rejected).
 *
 * A decimal number of at most 19 digits whose value is exact in the type is converted with one multiplication or division;
 * every other number goes through an exact big-integer comparison. The text is read to End, with no terminator needed.
 */

/** [-] decimal digits; an overflow is OutOfRange. */
UE_API FParseResult ParseInt64(const ANSICHAR* Begin, const ANSICHAR* End, int64& OutValue);

UE_API FParseResult ParseDouble(const ANSICHAR* Begin, const ANSICHAR* End, EFloatTextFormat Format, double& OutValue);

/** The float nearest to the number: one rounding, not a rounding to double first. */
UE_API FParseResult ParseFloat(const ANSICHAR* Begin, const ANSICHAR* End, EFloatTextFormat Format, float& OutValue);
} // namespace UE::TextureSynthesis::LinearModel

#undef UE_API
