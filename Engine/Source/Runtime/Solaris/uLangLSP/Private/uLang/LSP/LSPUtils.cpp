// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "uLang/LSP/LSPUtils.h"
#include "uLang/Common/Misc/MathUtils.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"

namespace uLang
{
namespace LSP
{

static constexpr char StubMacroText[] = "stub{";

size_t PositionToUTF8Offset(const SPosition& Position, const CUTF8StringView& Text)
{
    uint32_t LinesRemaining = Position._Row;
    const UTF8Char* Ch = Text._Begin;
    while (LinesRemaining > 0 && Ch < Text._End)
    {
        if (*Ch++ == '\n')
        {
            --LinesRemaining;
        }
    }
    return (Ch - Text._Begin) + UTF16ToUTF8Offset(Position._Column, CUTF8StringView(Ch, Text._End));
}

size_t UTF16CodePointLength(UniCodePoint CodePoint)
{
    return CodePoint < 0x10000 ? 1 : 2;
}

size_t UTF8ToUTF16Offset(size_t UTF8Offset, const CUTF8StringView& Text)
{
    size_t UTF16Offset = 0;
    UTF8Offset = CMath::Min(UTF8Offset, size_t(Text.ByteLen()));
    for (size_t Offset = 0; Offset < UTF8Offset;)
    {
        SUniCodePointLength CodePointLength = CUnicode::DecodeUTF8(Text._Begin + Offset, Text.ByteLen() - Offset);
        UTF16Offset += UTF16CodePointLength(CodePointLength._CodePoint);
        Offset += CodePointLength._ByteLengthUTF8;
    }
    return UTF16Offset;
}

size_t UTF16ToUTF8Offset(size_t UTF16Offset, const CUTF8StringView& Text)
{
    // In keeping with the LSP spec, if a LSP character value greater than the line length is requested
    // we clamp to the line length.
    if (Text.IsEmpty())
    {
        return 0;
    }

    size_t UTF8Offset = 0;
    for (size_t Offset = 0; Offset < UTF16Offset;)
    {
        SUniCodePointLength CodePointLength = CUnicode::DecodeUTF8(Text._Begin + UTF8Offset, Text.ByteLen() - UTF8Offset);
        Offset += UTF16CodePointLength(CodePointLength._CodePoint);
        UTF8Offset += CodePointLength._ByteLengthUTF8;
    }
    return UTF8Offset;
}

CUTF8String ApplyContentChanges(const CUTF8StringView& Text, const TArray<LSP::STextDocumentContentChangeEvent>& Changes)
{
    CUTF8StringBuilder Result(Text);
    for (const LSP::STextDocumentContentChangeEvent& Change : Changes)
    {
        // Is it a complete replacement for the text?
        if (!Change._Range)
        {
            // Yes,
            Result = Change._Text;
            continue;
        }

        // Find start and end index of the text to replace
        SIdxRange Range(
            uint32_t(PositionToUTF8Offset(Change._Range->GetBegin(), Result)),
            uint32_t(PositionToUTF8Offset(Change._Range->GetEnd(), Result)));
        CUTF8StringView RangeView(Result.ToStringView().SubView(Range));

        // Sanity check the length of the range against the length provided in the change event
        bool bRangeValid = true;
        if (Change._RangeLength)
        {
            size_t ComputedRangeLength = UTF8ToUTF16Offset(RangeView.ByteLen(), RangeView);
            bRangeValid = (ComputedRangeLength == size_t(*Change._RangeLength));
        }

        // If all is good, apply the change to the result string
        if (bRangeValid)
        {
            Result.ReplaceRange(Range, Change._Text);
        }
    }

    return Result.MoveToString();
}

TOptional<CUTF8String> UriToFilePath(const CUTF8StringView& Uri)
{
    if (Uri.StartsWith("file://"))
    {
        CUTF8StringBuilder Result(Uri.SubViewTrimBegin(7));

        for (int32_t Index = 0; Index < Result.ByteLen(); ++Index)
        {
            // Decode any %XX encoded characters
            if (Result[Index] == '%' && Index + 2 < Result.ByteLen())
            {
                UTF8Char C = 0;
                for (int Digit = 1; Digit <= 2; ++Digit)
                {
                    C *= 16;
                    UTF8Char HexC = Result[Index + Digit];
                    C += (HexC < '0') ? 0 :
                        (HexC <= '9') ? (HexC - '0') :
                        (HexC < 'A') ? 0 :
                        (HexC <= 'F') ? (HexC - ('A' - 10)) :
                        (HexC < 'a') ? 0 :
                        (HexC <= 'f') ? (HexC - ('a' - 10)) : 0;
                }
                Result.ReplaceRange(SIdxRange(Index, Index + 3), CUTF8StringView(&C, &C + 1));
            }
        }

        if (!Result.IsEmpty() && Result[0] == '/' && Result.ToStringView().Contains(':'))
        {
            Result.ReplaceRange(SIdxRange(0, 1), {});
        }

        return FilePathUtils::NormalizePath(Result.ToStringView());
    }

    return EResult::Error;
}

CUTF8String FilePathToUri(const CUTF8StringView& FilePath)
{
    // If it is empty, or already a URI, just return it
    if (FilePath.IsEmpty() || FilePath.StartsWith("file://"))
    {
        return FilePath;
    }

    CUTF8StringView Prefix("file:///");
    if (!FilePath.Contains(':'))
    {
        Prefix = Prefix.SubViewTrimEnd(1);
    }
    CUTF8StringBuilder Uri(Prefix);
    for (int32_t Index = 0; Index < FilePath.ByteLen(); ++Index)
    {
        UTF8Char Ch = FilePath[Index];
        if ((Ch >= 'A' && Ch <= 'Z')
            || (Ch >= 'a' && Ch <= 'z')
            || (Ch >= '0' && Ch <= '9')
            || Ch == '-'
            || Ch == '_'
            || Ch == '.'
            || Ch == '~'
            || Ch == '/') // Slash is technically not allowed but we allow it for compatibility with VSCode
        {
            Uri.Append(Ch);
        }
        else
        {
            static const char* HexDigits = "0123456789ABCDEF";
            Uri.Append('%');
            Uri.Append(HexDigits[Ch >> 4]);
            Uri.Append(HexDigits[Ch & 0xF]);
        }
    }
    return Uri.MoveToString();
}

CUTF8String PrettyPrintPlaceholders(const CUTF8StringView& Text, const bool bConvertToTabStops)
{
    if (Text.IsEmpty())
    {
        return "";
    }
    const CUTF8StringView StubText{StubMacroText};
    CUTF8StringBuilder Result;
    CUTF8StringView SearchText(Text);
    const UTF8Char* StartChar = SearchText._Begin;
    // In the LSP spec, tab stops start at 1 and 0 is a sentinel value to mean the final tab stop at the end of the snippet.
    // For more information, see: https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/#snippet_syntax
    int32_t TabStopCounter = 1;
    for (const UTF8Char* Char = SearchText._Begin; Char < SearchText._End; ++Char)
    {
        bool bMatch = true;
        const UTF8Char* SubChar = Char;
        for (const UTF8Char* StubChar = StubText._Begin; StubChar < StubText._End; ++SubChar, ++StubChar)
        {
            if (*SubChar != *StubChar)
            {
                bMatch = false;
                break;
            }
        }
        if (bMatch)
        {
            // Skip any whitespace or escaped characters since a stub might be in the format `stub{     "text"     }`
            while (CUnicode::IsWhitespaceASCII(*SubChar) || *SubChar == '\\')
            {
                ++SubChar;
            }
            // At this point, `Char` has the index at which the match begins. `SubChar` should have the index at which the match of the search term ends.
            if (*SubChar == '}')
            {
                Result.Append(CUTF8StringView(StartChar, Char));
                if (bConvertToTabStops)
                {
                    Result.AppendFormat("$%d", TabStopCounter);
                }
                StartChar = SubChar + 1;
            }
            else if (*SubChar == '"')
            {
                // NOTE: (yiliang.siew) Parse the text until we get to the end quote and end curly brace in order to place the tab stop text inside.
                // An example of a named tab stop in the LSP spec is `${3:foo}`.
                const UTF8Char* const StartOfStubNameChar = SubChar + 1;
                const UTF8Char* ScanChar = StartOfStubNameChar;
                CUTF8StringView StubNameText = "";
                bool bSecondQuoteFound = false;
                while (ScanChar < SearchText._End)
                {
                    if (*ScanChar == '"')
                    {
                        // If the double-quote is escaped, make sure that we don't include it.
                        StubNameText = CUTF8StringView(StartOfStubNameChar, *(ScanChar - 1) == '\\' ? ScanChar - 1 : ScanChar);
                        bSecondQuoteFound = true;
                        break;
                    }
                    else
                    {
                        ++ScanChar;
                    }
                }
                ULANG_ASSERTF(bSecondQuoteFound, "The format of the placeholder stub was not valid; mismatched double quote found!");
                Result.Append(CUTF8StringView(StartChar, Char));
                if (bConvertToTabStops)
                {
                    Result.AppendFormat("${%d:%s}", TabStopCounter, CUTF8String(StubNameText).AsCString());
                }
                else
                {
                    Result.Append(StubNameText);
                }
                StartChar = ScanChar + 2;    // Skip past the second quote and the closing curly brace of the `stub{"x"}` text.
            }
            ++TabStopCounter;
        }
    }
    Result.Append(CUTF8StringView(StartChar, SearchText._End));

    return Result.MoveToString();
}

} // namespace LSP
} // namespace uLang
