// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Text/VerseSyntaxTokenizer.h"

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Misc/CString.h"
#include "Misc/Char.h"

namespace
{
const TCHAR* VerseDeclarationKeywords[] =
{
	TEXT("alias"),
	TEXT("at"),
	TEXT("catch"),
	TEXT("do"),
	TEXT("else"),
	TEXT("in"),
	TEXT("is"),
	TEXT("live"),
	TEXT("next"),
	TEXT("of"),
	TEXT("over"),
	TEXT("ref"),
	TEXT("set"),
	TEXT("then"),
	TEXT("until"),
	TEXT("upon"),
	TEXT("var"),
	TEXT("when"),
	TEXT("where"),
	TEXT("while"),
	TEXT("with"),
};

const TCHAR* VerseControlKeywords[] =
{
	TEXT("break"),
	TEXT("continue"),
	TEXT("return"),
	TEXT("yield"),
};

const TCHAR* VerseLogicalKeywords[] =
{
	TEXT("and"),
	TEXT("not"),
	TEXT("or"),
};

const TCHAR* VerseBlockMacros[] =
{
	TEXT("block"),
	TEXT("branch"),
	TEXT("case"),
	TEXT("defer"),
	TEXT("for"),
	TEXT("if"),
	TEXT("loop"),
	TEXT("race"),
	TEXT("rush"),
	TEXT("spawn"),
	TEXT("sync"),
};

const TCHAR* VerseTypes[] =
{
	TEXT("any"),
	TEXT("castable_concrete_subtype"),
	TEXT("castable_subtype"),
	TEXT("castable_type"),
	TEXT("char"),
	TEXT("char32"),
	TEXT("class"),
	TEXT("comparable"),
	TEXT("concrete_subtype"),
	TEXT("concrete_type"),
	TEXT("enum"),
	TEXT("false"),
	TEXT("float"),
	TEXT("generator"),
	TEXT("int"),
	TEXT("logic"),
	TEXT("module"),
	TEXT("path"),
	TEXT("persistable"),
	TEXT("rational"),
	TEXT("true"),
	TEXT("tuple"),
	TEXT("type"),
	TEXT("void"),
	TEXT("weak_map"),
};
	
const TCHAR* VerseOperators[] =
{
	TEXT("!"),
	TEXT("*"),
	TEXT("*="),
	TEXT("+"),
	TEXT("+="),
	TEXT("-"),
	TEXT("-="),
	TEXT("->"),
	TEXT(".."),
	TEXT("/"),
	TEXT("/="),
	TEXT("<"),
	TEXT("<="),
	TEXT("<>"),
	TEXT("=>"),
	TEXT(">"),
	TEXT(">="),
	TEXT("?"),
	TEXT("^"),
	TEXT("|"),
	TEXT("to"),
};

const TCHAR* VersePunctuation[] =
{
	TEXT(":="),
	TEXT(":"),
	TEXT("="),
	TEXT("@"),
	TEXT("&"),
	TEXT("~"),
	TEXT("."),
	TEXT(","),
	TEXT(";"),
};

bool ContainsWord(TConstArrayView<const TCHAR*> Words, FStringView Text)
{
	for (const TCHAR* Word : Words)
	{
		if (Text.Equals(Word, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}
}

bool UE::VerseSyntaxHighlighter::Private::IsOperator(const FStringView Text)
{
	return ContainsWord(VerseOperators, Text);
}

bool UE::VerseSyntaxHighlighter::Private::IsPunctuation(const FStringView Text)
{
	return ContainsWord(VersePunctuation, Text);
}

bool UE::VerseSyntaxHighlighter::Private::IsIdentifierStart(TCHAR Char)
{
	return TChar<TCHAR>::IsAlpha(Char) || Char == TEXT('_');
}

bool UE::VerseSyntaxHighlighter::Private::IsIdentifierChar(TCHAR Char)
{
	return TChar<TCHAR>::IsAlnum(Char) || Char == TEXT('_');
}

UE::VerseSyntaxHighlighter::Private::EKeywordKind UE::VerseSyntaxHighlighter::Private::GetKeywordKind(const FStringView Identifier)
{
	if (ContainsWord(VerseDeclarationKeywords, Identifier))
	{
		return EKeywordKind::Declaration;
	}
	if (ContainsWord(VerseControlKeywords, Identifier))
	{
		return EKeywordKind::Control;
	}
	if (ContainsWord(VerseLogicalKeywords, Identifier))
	{
		return EKeywordKind::Logical;
	}
	if (ContainsWord(VerseBlockMacros, Identifier))
	{
		return EKeywordKind::BlockMacro;
	}
	if (ContainsWord(VerseTypes, Identifier))
	{
		return EKeywordKind::Type;
	}
	
	return EKeywordKind::None;
}



TSharedRef<FVerseSyntaxTokenizer> FVerseSyntaxTokenizer::Create()
{
	return MakeShareable(new FVerseSyntaxTokenizer());
}

void FVerseSyntaxTokenizer::Process(TArray<FTokenizedLine>& OutTokenizedLines, const FString& Input)
{
#if UE_ENABLE_ICU
	TArray<FTextRange> LineRanges;
	FTextRange::CalculateLineRangesFromString(Input, LineRanges);
	TokenizeLineRanges(Input, LineRanges, OutTokenizedLines);
#else
	FTokenizedLine FakeTokenizedLine;
	FakeTokenizedLine.Range = FTextRange(0, Input.Len());
	FakeTokenizedLine.Tokens.Emplace(FToken(ETokenType::Literal, FakeTokenizedLine.Range));
	OutTokenizedLines.Add(FakeTokenizedLine);
#endif
}

FVerseSyntaxTokenizer::FVerseSyntaxTokenizer()
{
	for (const TCHAR* Operator : VerseOperators)
	{
		Operators.Emplace(Operator);
	}
	for (const TCHAR* Punctuation : VersePunctuation)
	{
		Operators.Emplace(Punctuation);
	}
	
	// Sort in descending order of length.
	Operators.Sort([](const FStringView A, const FStringView B) { return A.Len() > B.Len(); });
}

int32 FVerseSyntaxTokenizer::ScanWhitespace(const FStringView Text)
{
	int32 Pos = 0;
	while (Pos < Text.Len() && TChar<TCHAR>::IsWhitespace(Text[Pos]))
	{
		Pos++;
	}
	return Pos;
}

int32 FVerseSyntaxTokenizer::ScanCharLiteral(const FStringView Text)
{
	// 'x' (raw character literal)
	if (Text.Len() >= 3 && Text[1] != TEXT('\'') && Text[1] != TEXT('\\') && Text[2] == TEXT('\''))
	{
		return 3;
	}

	// '\x' (escaped character literal)
	if (Text.Len() >= 4 && Text[1] == TEXT('\\') && Text[3] == TEXT('\''))
	{
		return 4;
	}

	// Scan until we hit a single quote or end of line. The marshaller will mark it as an invalid token.
	int32 Pos = 1;
	while (Pos < Text.Len() && Text[Pos] != TEXT('\''))
	{
		// If we hit a double-quote or end of block comment, fail the tokenizing for char literal. 
		// That way the marshaller can instead try continuing with a string context.
		if (Text[Pos] == TEXT('"') || 
			Text[Pos] == TEXT('{') ||
			Text[Pos] == TEXT('}') ||
			(Pos + 1 < Text.Len() && (
				(Text[Pos] == TEXT('#') && Text[Pos + 1] == TEXT('>')) ||
				(Text[Pos] == TEXT('<') && Text[Pos + 1] == TEXT('#')))))
		{
			return 0;
		}
		
		Pos++;
	}
	
	return (Pos < Text.Len() && Text[Pos] == TEXT('\'')) ? Pos + 1 : Pos;
}

int32 FVerseSyntaxTokenizer::ScanPath(const FStringView Text)
{
	using namespace UE::VerseSyntaxHighlighter::Private;
	
	auto IsSegmentChar = [](TCHAR Char)
	{
		return IsIdentifierChar(Char) || Char == TEXT('-') || Char == TEXT('.');
	};

	// A segment is '/' followed by an identifier start and then any run of word, '-' or '.' characters.
	auto ScanSegment = [&Text, &IsSegmentChar](int32 Pos) -> int32
	{
		if (Pos + 1 < Text.Len() && Text[Pos] == TEXT('/') && IsIdentifierStart(Text[Pos + 1]))
		{
			Pos += 2;
			while (Pos < Text.Len() && IsSegmentChar(Text[Pos]))
			{
				Pos++;
			}
			return Pos;
		}
		return INDEX_NONE;
	};

	// Multi-segment path with an optional '@version' on the first segment: /Verse.org/Native, /Fortnite.com@1.0/Devices
	int32 Pos = ScanSegment(0);
	if (Pos != INDEX_NONE)
	{
		if (Pos + 1 < Text.Len() && Text[Pos] == TEXT('@') && IsSegmentChar(Text[Pos + 1]))
		{
			Pos++;
			while (Pos < Text.Len() && IsSegmentChar(Text[Pos]))
			{
				Pos++;
			}
		}

		int32 NumExtraSegments = 0;
		for (int32 SegmentEnd = ScanSegment(Pos); SegmentEnd != INDEX_NONE; SegmentEnd = ScanSegment(Pos))
		{
			Pos = SegmentEnd;
			NumExtraSegments++;
		}

		if (NumExtraSegments > 0)
		{
			return Pos;
		}
	}

	// Single segment that contains a dot: /Verse.org
	if (Text.Len() > 1 && IsIdentifierStart(Text[1]))
	{
		Pos = 2;
		while (Pos < Text.Len() && (IsIdentifierChar(Text[Pos]) || Text[Pos] == TEXT('-')))
		{
			Pos++;
		}
		if (Pos + 1 < Text.Len() && Text[Pos] == TEXT('.') && IsSegmentChar(Text[Pos + 1]))
		{
			Pos++;
			while (Pos < Text.Len() && IsSegmentChar(Text[Pos]))
			{
				Pos++;
			}
			return Pos;
		}
	}

	return 0;
}

int32 FVerseSyntaxTokenizer::ScanIdentifier(const FStringView Text)
{
	using namespace UE::VerseSyntaxHighlighter::Private;
	
	int32 Pos = 1;
	while (Pos < Text.Len() && IsIdentifierChar(Text[Pos]))
	{
		Pos++;
	}
	return Pos;
}

int32 FVerseSyntaxTokenizer::ScanNumber(const FStringView Text)
{
	// 0x.., 0o.., 0u.. (the grammar accepts hex digits for all three)
	if (Text.Len() >= 3 && Text[0] == TEXT('0') && 
		(Text[1] == TEXT('x') || Text[1] == TEXT('o') || Text[1] == TEXT('u')) && 
		TChar<TCHAR>::IsHexDigit(Text[2])
	)
	{
		int32 Pos = 3;
		while (Pos < Text.Len() && TChar<TCHAR>::IsHexDigit(Text[Pos]))
		{
			Pos++;
		}
		return Pos;
	}

	auto ScanDigits = [&Text](int32 Pos) -> int32
		{
			while (Pos < Text.Len() && TChar<TCHAR>::IsDigit(Text[Pos]))
			{
				Pos++;
			}
			return Pos;
		};
	
	// Decimal with optional fraction and exponent. A trailing identifier or '%' is a unit and is tokenized separately.
	int32 Pos = ScanDigits(0);
	if (Pos + 1 < Text.Len() && Text[Pos] == TEXT('.') && TChar<TCHAR>::IsDigit(Text[Pos + 1]))
	{
		Pos = ScanDigits(Pos + 1);
	}
	if (Pos < Text.Len() && Text[Pos] == TEXT('e'))
	{
		int32 ExponentPos = Pos + 1;
		if (ExponentPos < Text.Len() && (Text[ExponentPos] == TEXT('+') || Text[ExponentPos] == TEXT('-')))
		{
			ExponentPos++;
		}
		if (ExponentPos < Text.Len() && TChar<TCHAR>::IsDigit(Text[ExponentPos]))
		{
			Pos = ScanDigits(ExponentPos);
		}
	}
	return Pos;
}

int32 FVerseSyntaxTokenizer::ScanSpecifier(const FStringView Text)
{
	using namespace UE::VerseSyntaxHighlighter::Private;
	
	// Specifiers are '<' identifier '>'
	if (Text.Len() < 3 || !IsIdentifierStart(Text[1]))
	{
		return 0;
	}
	
	int32 Pos = 2;
	while (Pos < Text.Len() && IsIdentifierChar(Text[Pos]))
	{
		Pos++;
	}
	if (Pos < Text.Len() && Text[Pos] == TEXT('>'))
	{
		return Pos + 1;
	}
	return 0;
}

int32 FVerseSyntaxTokenizer::ScanOperator(const FStringView Text) const
{
	for (const FStringView& Operator : Operators)
	{
		if (Text.StartsWith(Operator, ESearchCase::CaseSensitive))
		{
			return Operator.Len();
		}
	}
	return 0;
}

void FVerseSyntaxTokenizer::TokenizeLineRanges(const FString& Input, const TArray<FTextRange>& LineRanges, TArray<FTokenizedLine>& OutTokenizedLines) const
{
	using namespace UE::VerseSyntaxHighlighter::Private;
	
	for (const FTextRange& LineRange : LineRanges)
	{
		FTokenizedLine TokenizedLine;
		TokenizedLine.Range = LineRange;

		if (TokenizedLine.Range.IsEmpty())
		{
			TokenizedLine.Tokens.Emplace(FToken(ETokenType::Literal, TokenizedLine.Range));
		}
		else
		{
			const int32 LineEnd = LineRange.EndIndex;
			int32 CurrentOffset = LineRange.BeginIndex;

			while (CurrentOffset < LineEnd)
			{
				const TCHAR CurrentChar = Input[CurrentOffset];
				const TCHAR NextChar = (CurrentOffset + 1 < LineEnd) ? Input[CurrentOffset + 1] : TEXT('\0');
				TStringView TokenString(&Input[CurrentOffset], LineEnd - CurrentOffset);

				ETokenType TokenType = ETokenType::Syntax;
				int32 TokenEnd = CurrentOffset;

				if (TChar<TCHAR>::IsWhitespace(CurrentChar))
				{
					TokenType = ETokenType::Literal;
					TokenEnd = ScanWhitespace(TokenString) + CurrentOffset;
				}
				// '<#>' opens an indented comment. Keep it a single token so it is never mistaken for a block comment opener.
				else if (CurrentChar == TEXT('<') && NextChar == TEXT('#') && CurrentOffset + 2 < LineEnd && Input[CurrentOffset + 2] == TEXT('>'))
				{
					TokenEnd = CurrentOffset + 3;
				}
				else if ((CurrentChar == TEXT('<') && NextChar == TEXT('#')) || (CurrentChar == TEXT('#') && NextChar == TEXT('>')))
				{
					TokenEnd = CurrentOffset + 2;
				}
				else if (CurrentChar == TEXT('#') || CurrentChar == TEXT('"') || CurrentChar == TEXT('%'))
				{
					TokenEnd = CurrentOffset + 1;
				}
				else if (CurrentChar == TEXT('\\'))
				{
					// Pair a backslash with the escaped character so that '\"' and '\{' inside a string are never
					// mistaken for a string delimiter or an interpolation. Outside strings this pair is just text.
					static const TCHAR* EscapableChars = TEXT("rnt'\"\\{}#<>&~");
					const bool bIsEscape = NextChar != TEXT('\0') && FCString::Strchr(EscapableChars, NextChar) != nullptr;
					TokenEnd = CurrentOffset + (bIsEscape ? 2 : 1);
					TokenType = bIsEscape ? ETokenType::Syntax : ETokenType::Literal;
				}
				else if (CurrentChar == TEXT('\''))
				{
					TokenEnd = ScanCharLiteral(TokenString) + CurrentOffset;
				}
				// This can conflict with division on class members (e.g. 'Sum = Damage/Player.Count'). Requires
				// much more context to disambiguate.
				else if (CurrentChar == TEXT('/') && IsIdentifierStart(NextChar))
				{
					TokenEnd = ScanPath(TokenString) + CurrentOffset;
				}
				else if (IsIdentifierStart(CurrentChar))
				{
					TokenEnd = ScanIdentifier(TokenString) + CurrentOffset;
				}
				else if (TChar<TCHAR>::IsDigit(CurrentChar))
				{
					TokenEnd = ScanNumber(TokenString) + CurrentOffset;
				}
				else if (CurrentChar == TEXT('<'))
				{
					TokenEnd = ScanSpecifier(TokenString) + CurrentOffset;
				}
				else if (CurrentChar == TEXT('{') || CurrentChar == TEXT('}') || CurrentChar == TEXT('(') || CurrentChar == TEXT(')') || CurrentChar == TEXT('[') || CurrentChar == TEXT(']'))
				{
					TokenEnd = CurrentOffset + 1;
				}

				if (TokenEnd == CurrentOffset)
				{
					TokenEnd = ScanOperator(TokenString) + CurrentOffset;
				}

				// If none matched, consume the character as text
				if (TokenEnd == CurrentOffset)
				{
					TokenType = ETokenType::Literal;
					TokenEnd = CurrentOffset + 1;
				}

				check(TokenEnd <= LineEnd);
				TokenizedLine.Tokens.Emplace(FToken(TokenType, FTextRange(CurrentOffset, TokenEnd)));
				CurrentOffset = TokenEnd;
			}
		}

		OutTokenizedLines.Add(MoveTemp(TokenizedLine));
	}
}
