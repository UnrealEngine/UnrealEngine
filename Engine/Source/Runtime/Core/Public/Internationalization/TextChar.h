// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/**
 * Utility for performing character checks.
 * The implementation can be found in LegacyText.cpp and ICUText.cpp.
 */
class FTextChar
{
public:
	/**
	* Return UTF32CHAR codepoint. Buffer must be a null terminated string and at least 1 character long
	* EX: FString Name;
	*     if (Name.Len() > 1)
	*	  	  const UTF32CHAR FirstLetter = FTextChar::GetCodepoint(*Name);
	*/
	[[nodiscard]] static CORE_API UTF32CHAR GetCodepoint( const TCHAR* Buffer, int32* OutNumTCHARInCodepoint = nullptr );

	/**
	* Determine whether the specified code point is a letter character.
	*/
	[[nodiscard]] static CORE_API bool IsAlpha( const UTF32CHAR Codepoint );

	/**
	* Determine whether the Char code is a whitespace character.
	* TCHAR should either be UTF-16 or UTF-32, so we should be fine to cast it to a UChar32 for the whitespace
	* check, since whitespace is never a pair of UTF-16 characters
	* EX: TChar Char;
	*     IsWhitespace(static_cast<UTF32CHAR>(Char));
	*/
	[[nodiscard]] static CORE_API bool IsWhitespace( const UTF32CHAR Codepoint );

	[[nodiscard]] static CORE_API UTF32CHAR ToLower( const UTF32CHAR Codepoint );

	[[nodiscard]] static CORE_API UTF32CHAR ToUpper( const UTF32CHAR Codepoint );
};
