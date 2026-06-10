// Copyright Epic Games, Inc. All Rights Reserved.

#include "VplUtil.h"

#include "uLang/Common/Text/UTF8StringBuilder.h"

namespace VPLUtils
{
bool TryAddTrailingNewLineToText(uLang::CUTF8String& Text)
{
	const uLang::CUTF8StringView& Str = Text.ToStringView();
	if ((Str.ByteLen() > 0 && Str[Str.ByteLen() - 1] != '\n') || Str.ByteLen() == 0)
	{
		uLang::CUTF8StringBuilder StrWithNewline;
		StrWithNewline.Append(Text);
		StrWithNewline.Append('\n');
		Text = StrWithNewline.ToStringView();
		return true;
	}
	return false;
}

bool TryRemoveTrailingNewLineFromText(uLang::CUTF8String& Text)
{
	const uLang::CUTF8StringView& StrView = Text.ToStringView();
	if (StrView.ByteLen() > 0 && StrView[StrView.ByteLen() - 1] == '\n')
	{
		const uLang::CUTF8StringView& TrimmedStrView = StrView.SubViewTrimEnd(1);
		Text = TrimmedStrView;
		return true;
	}
	return false;
}

ELineEndings DetermineLineEndingsFromText(const uLang::CUTF8StringView& Text)
{
	int32_t CurIndex = 0;
	int32_t NumLFs = 0;
	int32_t NumCRLFs = 0;
	for (; CurIndex < Text.ByteLen(); ++CurIndex)
	{
		if (Text[CurIndex] == '\n')
		{
			if (CurIndex > 0 && Text[CurIndex - 1] == '\r')
			{
				++NumCRLFs;
			}
			else
			{
				++NumLFs;
			}
		}
	}
	return NumCRLFs > NumLFs ? ELineEndings::ELineEndings_CRLF : ELineEndings::ELineEndings_LF;
}

int32_t ReplaceWithCRLFLineEndingsForText(uLang::CUTF8String& Text)
{
	int32_t NumReplacements = 0;
	uLang::CUTF8StringBuilder NewText(Text);
	for (int32_t i = Text.ByteLen() - 1; i > 0; --i)
	{
		if (Text[i] == '\n')
		{
			// NOTE: (YiLiangSiew) Skip existing CRLF line endings.
			if (i > 0 && Text[i - 1] == '\r')
			{
				continue;
			}
			NewText.InsertAt(i, "\r");
			++NumReplacements;
		}
	}
	Text = NewText.MoveToString();
	return NumReplacements;
}

int32_t ReplaceWithLFLineEndingsForText(uLang::CUTF8String& Text)
{
	int32_t NumReplacements = 0;
	uLang::CUTF8StringBuilder NewText(Text);
	for (int32_t i = Text.ByteLen() - 1; i > 0; --i)
	{
		if (Text[i] == '\r')
		{
			NewText.ReplaceRange({static_cast<uint32_t>(i), static_cast<uint32_t>(i + 1)}, "");
			++NumReplacements;
		}
	}
	Text = NewText.MoveToString();
	return NumReplacements;
}

EIndentationMethod DetermineIndentationMethodForText(const uLang::CUTF8StringView& Text, int32_t& OutNumIndents)
{
	if (Text.IsEmpty())
	{
		OutNumIndents = 0;
		return EIndentationMethod::EIndentationMethod_None;
	}
	int32_t NumTabs = 0;
	int32_t NumSpaces = 0;
	for (uLang::CUTF8StringView::UnicodeConstIterator It = Text.begin(); It != Text.end(); ++It)
	{
		const uLang::UTF8Char* CurrentByte = It.CurrentByte();
		if (!uLang::CUnicode::IsWhitespaceASCII(*CurrentByte))
		{
			break;
		}
		if (*CurrentByte == ' ')
		{
			++NumSpaces;
		}
		else if (*CurrentByte == '\t')
		{
			++NumTabs;
		}
	}
	if (NumTabs == 0 && NumSpaces == 0)
	{
		OutNumIndents = 0;
		return EIndentationMethod::EIndentationMethod_None;
	}
	else if (NumTabs > 0 && NumSpaces > 0)
	{
		OutNumIndents = NumTabs + NumSpaces;
		return EIndentationMethod::EIndentationMethod_Mixed;
	}
	else if (NumSpaces > 0)
	{
		OutNumIndents = NumSpaces;
		return EIndentationMethod::EIndentationMethod_Spaces;
	}
	else
	{
		OutNumIndents = NumTabs;
		return EIndentationMethod::EIndentationMethod_Tabs;
	}
}

uLang::CUTF8String IndentText(const uLang::CUTF8StringView& Text, const int32_t NumIndents, const EIndentationMethod IndentationMethod)
{
	// NOTE: (YiLiangSiew) We do not indent empty text.
	if (Text.IsEmpty())
	{
		return "";
	}
	uLang::UTF8Char IndentationChar = 0;
	switch (IndentationMethod)
	{
		case VPLUtils::EIndentationMethod::EIndentationMethod_None:
			return Text;
		case VPLUtils::EIndentationMethod::EIndentationMethod_Tabs:
			IndentationChar = '\t';
			break;
		case VPLUtils::EIndentationMethod::EIndentationMethod_Mixed:	  // falls through
		case VPLUtils::EIndentationMethod::EIndentationMethod_Spaces:	  // falls through
		default:
			IndentationChar = ' ';
			break;
		case VPLUtils::EIndentationMethod::EIndentationMethod_Count:
			ULANG_UNREACHABLE();
	}
	uLang::CUTF8StringBuilder IndentText;
	for (int32_t Index = 0; Index < NumIndents; ++Index)
	{
		IndentText.Append(IndentationChar);
	}
	const uLang::CUTF8String IndentTextToInsert = IndentText.MoveToString();
	uLang::CUTF8StringBuilder IndentedText(Text);
	uLang::UTF8Char LastCharSeen = Text.LastByte();
	for (int32_t Index = Text.ByteLen() - 1; Index >= 0; --Index)
	{
		if (Text[Index] == '\n')
		{
			// NOTE: (YiLiangSiew) If there are two newlines in a row, no need to indent it.
			if (LastCharSeen == '\n')
			{
				continue;
			}
			else
			{
				IndentedText.InsertAt(Index + 1, IndentTextToInsert);
			}
		}
		LastCharSeen = Text[Index];
	}
	// NOTE: (YiLiangSiew) The first line always should be indented anyway.
	IndentedText.InsertAt(0, IndentTextToInsert);
	return IndentedText.MoveToString();
}

int32_t GetNumLinesInText(const uLang::CUTF8StringView& Text)
{
	int32_t Result = 0;
	if (Text.IsEmpty())
	{
		return Result;
	}
	++Result;
	for (uLang::CUTF8StringView::UnicodeConstIterator It = Text.begin(); It != Text.end(); ++It)
	{
		const uLang::UTF8Char CurrentChar = *It.CurrentByte();
		if (CurrentChar == '\n')
		{
			++Result;
		}
	}
	return Result;
}

}	 // namespace VPLUtils
