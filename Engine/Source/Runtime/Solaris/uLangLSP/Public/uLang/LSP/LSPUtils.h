// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "uLang/LSP/LSP.h"

namespace uLang
{
namespace LSP
{

/**
 * Given an LSP Position, and the text string it belongs to, compute the equivalent byte offset in the string
 */
ULANGLSP_API size_t PositionToUTF8Offset(const SPosition& Position, const CUTF8StringView& Text);

/**
 * Given an UTF-8 encoded string and a byte offset into it, return offset into the equivalent UTF-16 encoded version of it
 */
ULANGLSP_API size_t UTF8ToUTF16Offset(size_t UTF8Offset, const CUTF8StringView& Text);

/**
 * Given an UTF-8 encoded string and a word offset into the equivalent UTF-16 encoded version of it, return offset into the UTF-8 encoded string
 */
ULANGLSP_API size_t UTF16ToUTF8Offset(size_t UTF16Offset, const CUTF8StringView& Text);

/**
 * Given an UTF-8 encoded string and a word offset into the equivalent UTF-16 encoded version of it, return offset into the UTF-8 encoded string
 */
ULANGLSP_API CUTF8String ApplyContentChanges(const CUTF8StringView& Text, const TArray<LSP::STextDocumentContentChangeEvent>& Changes);

/**
 * Given a uri, convert to file path
 */
ULANGLSP_API TOptional<CUTF8String> UriToFilePath(const CUTF8StringView& Uri);

/**
 * Given a file path, convert to uri
 */
ULANGLSP_API CUTF8String FilePathToUri(const CUTF8StringView& FilePath);

/** 
 * Pretty-prints a given completion candidate text with Verse `stub{}` placeholders.
 * 
 * @param Text 				The completion text to convert.
 * @param bConvertToTabStops 	If set to `true`, will convert the placeholders to LSP-compatible tab stops.
 * 
 * @return 					A copy of the newly-formatted text.
 */
ULANGLSP_API CUTF8String PrettyPrintPlaceholders(const CUTF8StringView& Text, const bool bConvertToTabStops);

} // namespace LSP
} // namespace uLang
