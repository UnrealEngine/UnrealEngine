// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/UTF8StringView.h"

namespace VerseLegacy::VersePathUtils
{
/// Path with each separator From replaced by To.  A separator inside an identifier's quoted span (`name'a.b/c'`) is part
/// of the identifier and is kept; the span can't itself contain a quote.
inline CUTF8String ReplaceSeparators(const CUTF8StringView& Path, UTF8Char From, UTF8Char To)
{
    CUTF8StringBuilder Result;
    bool bInQuotedSpan = false;
    for (int32_t Index = 0; Index < Path.ByteLen(); ++Index)
    {
        UTF8Char Char = Path[Index];
        if (Char == '\'')
        {
            bInQuotedSpan = !bInQuotedSpan;
        }
        else if (!bInQuotedSpan && Char == From)
        {
            Char = To;
        }
        Result.Append(Char);
    }
    return Result.MoveToString();
}
} // namespace VerseLegacy::VersePathUtils
