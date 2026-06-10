// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "uLang/Common/Text/UTF8String.h"

namespace VPLUtils
{
enum class ELineEndings : int8_t
{
	ELineEndings_CRLF,
	ELineEndings_LF,

	ELineEndings_Count
};

enum class EIndentationMethod : int8_t
{
	EIndentationMethod_Tabs,
	EIndentationMethod_Spaces,
	EIndentationMethod_Mixed,
	EIndentationMethod_None,

	EIndentationMethod_Count
};

SOLARISBRIDGE_API bool TryAddTrailingNewLineToText(uLang::CUTF8String& Text);
SOLARISBRIDGE_API bool TryRemoveTrailingNewLineFromText(uLang::CUTF8String& Text);

/**
 * Attempts to determine if the given string uses CRLF/LF line endings.
 *
 * @param Text 	The string to check.
 *
 * @return 		The type of line endings determined that the text uses.
 */
SOLARISBRIDGE_API ELineEndings DetermineLineEndingsFromText(const uLang::CUTF8StringView& Text);

/**
 * Replaces the `Text`'s line endings in-place to CRLF (Windows-style).
 *
 * @param Text 				The string to replace line endings for. All existing line endings will be replaced.
 *
 * @return 					The number of line endings replaced.
 */
SOLARISBRIDGE_API int32_t ReplaceWithCRLFLineEndingsForText(uLang::CUTF8String& Text);

/**
 * Replaces the `Text`'s line endings in-place to LF (Unix-style).
 *
 * @param Text 				The string to replace line endings for. All existing line endings will be replaced.
 *
 * @return 					The number of line endings replaced.
 */
SOLARISBRIDGE_API int32_t ReplaceWithLFLineEndingsForText(uLang::CUTF8String& Text);

/** 
 * Determines whether tabs/spaces are being used for indentation of a specific line.
 * 
 * @param Text 				The line of text to get the indentation type for. This must include the whitespace used for indentation.
 * @param OutNumIndents 		The number of indentation characters discovered.
 * 
 * @return 					The type of indentation that was being used for this line of text.
 */
SOLARISBRIDGE_API EIndentationMethod DetermineIndentationMethodForText(const uLang::CUTF8StringView &Text, int32_t& OutNumIndents);

/** 
 * Indents the given `Text` by the specified amount.
 * 
 * @param Text 			The text to indent in-place. Empty strings are not indented, and neither are blank lines.
 * @param NumIndents 		The number of indents to use for indentation.
 * @param IndentMethod 	The type of indentation to use.
 */
SOLARISBRIDGE_API uLang::CUTF8String IndentText(const uLang::CUTF8StringView& Text, const int32_t NumIndents, const EIndentationMethod IndentationMethod);

/** 
 * Determines the number of lines that a given string has. 
 * 
 * @param Text 	The string to determine the number of lines for.
 * 
 * @return 		The number of lines. An empty string has 0 lines, while a string with no line-ending characters
 * 				will return a value of 1.
 */
SOLARISBRIDGE_API int32_t GetNumLinesInText(const uLang::CUTF8StringView& Text);

};	  // namespace VPLUtils
