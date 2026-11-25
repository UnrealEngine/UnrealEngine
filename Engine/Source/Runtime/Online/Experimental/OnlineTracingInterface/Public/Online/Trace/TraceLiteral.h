// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"

namespace UE::Online::Trace::Private
{

/**
 * Not constexpr: reaching it while checking a literal at compile time makes that compilation fail. Where consteval
 * is not available the check can run when the program runs instead, and fails there in builds with checks.
 */
inline void TraceNameMustBePrintableAsciiAndNotEmpty()
{
	checkf(false, TEXT("A trace name must be a non-empty literal of printable ASCII characters."));
}

/** Not constexpr, for the same reason as TraceNameMustBePrintableAsciiAndNotEmpty. */
inline void TraceScopeNameMustUseOnlyLettersDigitsDotsUnderscoresAndDashes()
{
	checkf(false, TEXT("A trace scope name must be non-empty and use only letters, digits, '.', '_' and '-'."));
}

/** Fails, at compile time when evaluated there, for an empty literal or one with a character outside printable ASCII. */
constexpr void CheckTraceLiteral(const ANSICHAR* Literal, const int32 Length)
{
	if (Length <= 0)
	{
		TraceNameMustBePrintableAsciiAndNotEmpty();
	}
	for (int32 Index = 0; Index < Length; ++Index)
	{
		if (Literal[Index] < ' ' || Literal[Index] > '~')
		{
			TraceNameMustBePrintableAsciiAndNotEmpty();
		}
	}
}

/** True for a non-empty name of letters, digits, '.', '_' and '-', which can also name a configuration section. */
constexpr bool IsTraceScopeName(const ANSICHAR* Name, const int32 Length)
{
	if (Length <= 0)
	{
		return false;
	}
	for (int32 Index = 0; Index < Length; ++Index)
	{
		const ANSICHAR Char = Name[Index];
		const bool bAllowed = (Char >= 'a' && Char <= 'z') || (Char >= 'A' && Char <= 'Z') || (Char >= '0' && Char <= '9')
			|| Char == '.' || Char == '_' || Char == '-';
		if (!bAllowed)
		{
			return false;
		}
	}
	return true;
}

/** Fails, at compile time when evaluated there, for a scope name IsTraceScopeName refuses. */
constexpr void CheckTraceScopeName(const ANSICHAR* Name, const int32 Length)
{
	if (!IsTraceScopeName(Name, Length))
	{
		TraceScopeNameMustUseOnlyLettersDigitsDotsUnderscoresAndDashes();
	}
}

} // UE::Online::Trace::Private
