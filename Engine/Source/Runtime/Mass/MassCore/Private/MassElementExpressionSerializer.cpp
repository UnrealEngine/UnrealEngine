// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassElementExpressionSerializer.h"
#include "Misc/Char.h"

#if WITH_MASS_EXPRESSION_SERIALIZATION

namespace UE::Mass
{

// ------------------------------------------------------------------
// Concrete stream implementations (private to this translation unit)
// ------------------------------------------------------------------

class FMassExpressionSaveStream final : public FMassExpressionStream
{
public:
	explicit FMassExpressionSaveStream(FString& InOutput) : Output(InOutput) {}

	void Append(FStringView Text) override
	{
		Output.Append(Text);
	}

private:
	FString& Output;
};


// ------------------------------------------------------------------
// Non-template ToString helpers
// ------------------------------------------------------------------

static void WriteValueImpl(TConstArrayView<EMassExpressionToken> Tokens, int32& TokenIndex, int32& ElementIndex,
	Private::FExportElementCallback ExportElement, FMassExpressionStream& Stream);

static void WriteRangeImpl(TConstArrayView<EMassExpressionToken> Tokens, int32& TokenIndex, int32& ElementIndex,
	Private::FExportElementCallback ExportElement, FMassExpressionStream& Stream)
{
	const int32 NumTokens = Tokens.Num();
	WriteValueImpl(Tokens, TokenIndex, ElementIndex, ExportElement, Stream);

	while (TokenIndex < NumTokens)
	{
		const EMassExpressionToken Token = Tokens[TokenIndex++];
		switch (Token)
		{
		case EMassExpressionToken::And:
			Stream.Append(TEXT(" && "));
			WriteValueImpl(Tokens, TokenIndex, ElementIndex, ExportElement, Stream);
			break;
			
		case EMassExpressionToken::Or:
			Stream.Append(TEXT(" || "));
			WriteValueImpl(Tokens, TokenIndex, ElementIndex, ExportElement, Stream);
			break;
			
		case EMassExpressionToken::ScopeClose:
			Stream.Append(TEXT(" )"));
			return;
			
		default:
			checkf(false, TEXT("TMassElementExpressionSerializer: unexpected token %d in ToString."),
				static_cast<int32>(Token));
			return;
		}
	}
}

static void WriteValueImpl(TConstArrayView<EMassExpressionToken> Tokens, int32& TokenIndex, int32& ElementIndex,
	Private::FExportElementCallback ExportElement, FMassExpressionStream& Stream)
{
	const int32 NumTokens = Tokens.Num();

	while (TokenIndex < NumTokens && Tokens[TokenIndex] == EMassExpressionToken::Not)
	{
		Stream.Append(TEXT("!"));
		++TokenIndex;
	}

	if (TokenIndex < NumTokens && Tokens[TokenIndex] == EMassExpressionToken::ScopeOpen)
	{
		Stream.Append(TEXT("( "));
		++TokenIndex;
		WriteRangeImpl(Tokens, TokenIndex, ElementIndex, ExportElement, Stream);
	}
	else
	{
		ExportElement(ElementIndex, Stream);
		++ElementIndex;
	}
}

FString Private::ToStringImpl(TConstArrayView<EMassExpressionToken> Tokens, int32 NumElements, FExportElementCallback ExportElement)
{
	if (Tokens.IsEmpty())
	{
		FString Result;
		if (NumElements > 0)
		{
			FMassExpressionSaveStream Stream(Result);
			ExportElement(0, Stream);
		}
		return Result;
	}

	FString Result;
	FMassExpressionSaveStream Stream(Result);
	int32 TokenIndex = 0;
	int32 ElementIndex = 0;
	WriteRangeImpl(Tokens, TokenIndex, ElementIndex, ExportElement, Stream);
	return Result;
}

bool Private::IsWhitespaceOnly(FStringView ExpressionString)
{
	for (const TCHAR Character : ExpressionString)
	{
		if (!FChar::IsWhitespace(Character))
		{
			return false;
		}
	}
	return true;
}

// ------------------------------------------------------------------
// FTokenIterator
// ------------------------------------------------------------------

void FTokenIterator::SkipWhitespace()
{
	while (!Cursor.IsEmpty() && FChar::IsWhitespace(Cursor[0]))
	{
		Cursor = Cursor.Mid(1);
	}
}

EToken FTokenIterator::Next()
{
	if (!bSuccess)
	{
		TokenType = EToken::End;
		TokenValue = {};
		return EToken::End;
	}

	SkipWhitespace();

	TokenType = EToken::End;
	TokenValue = {};

	if (!Cursor.IsEmpty())
	{
		// Dispatch on the first character, ordered by ASCII value.
		switch (Cursor[0])
		{
		case TEXT('!'):
		{
			TokenValue = Cursor.Left(1);
			Cursor = Cursor.Mid(1);
			TokenType = EToken::Not;
			return EToken::Not;
		}
		case TEXT('"'):
		{
			// Scan for closing ". TokenValue is set to the content between the quotes (no surrounding " chars).
			int32 ContentEnd = 1;
			while (ContentEnd < Cursor.Len() && Cursor[ContentEnd] != TEXT('"'))
			{
				++ContentEnd;
			}
			if (ContentEnd >= Cursor.Len())
			{
				// Reached end-of-input without a closing quote — malformed token.
				bSuccess = false;
			}
			TokenValue = Cursor.Mid(1, ContentEnd - 1);
			Cursor = Cursor.Mid(ContentEnd < Cursor.Len() ? ContentEnd + 1 : ContentEnd);
			TokenType = EToken::QuotedString;
			return EToken::QuotedString;
		}
		case TEXT('&'):
		{
			if (Cursor.Len() >= 2 && Cursor[1] == TEXT('&'))
			{
				TokenValue = Cursor.Left(2);
				Cursor = Cursor.Mid(2);
				TokenType = EToken::And;
				return EToken::And;
			}
			break; // lone & falls through to Word
		}
		case TEXT('('):
		{
			TokenValue = Cursor.Left(1);
			Cursor = Cursor.Mid(1);
			TokenType = EToken::ParenOpen;
			return EToken::ParenOpen;
		}
		case TEXT(')'):
		{
			TokenValue = Cursor.Left(1);
			Cursor = Cursor.Mid(1);
			TokenType = EToken::ParenClose;
			return EToken::ParenClose;
		}
		case TEXT('<'):
		{
			TokenValue = Cursor.Left(1);
			Cursor = Cursor.Mid(1);
			TokenType = EToken::AngleOpen;
			return EToken::AngleOpen;
		}
		case TEXT('>'):
		{
			TokenValue = Cursor.Left(1);
			Cursor = Cursor.Mid(1);
			TokenType = EToken::AngleClose;
			return EToken::AngleClose;
		}
		case TEXT(','):
		{
			TokenValue = Cursor.Left(1);
			Cursor = Cursor.Mid(1);
			TokenType = EToken::Comma;
			return EToken::Comma;
		}
		case TEXT(':'):
		{
			if (Cursor.Len() >= 2 && Cursor[1] == TEXT(':'))
			{
				TokenValue = Cursor.Left(2);
				Cursor = Cursor.Mid(2);
				TokenType = EToken::ColonColon;
				return EToken::ColonColon;
			}
			break; // lone : falls through to Word
		}
		case TEXT('|'):
		{
			if (Cursor.Len() >= 2 && Cursor[1] == TEXT('|'))
			{
				TokenValue = Cursor.Left(2);
				Cursor = Cursor.Mid(2);
				TokenType = EToken::Or;
				return EToken::Or;
			}
			break; // lone | falls through to Word
		}
		default:
			break;
		}

		// Reached only by cases that break without returning (lone &, :, |, and default).
		// Every named token case returns early above, so TokenType is still End here.
		checkf(TokenType == EToken::End, TEXT("FTokenIterator::Next: unexpected TokenType before word parse")); //-V547

		// Word: any run of non-special, non-whitespace characters
		int32 Length = 0;
		while (Length < Cursor.Len())
		{
			const TCHAR C = Cursor[Length];
			if (FChar::IsWhitespace(C) ||
				C == TEXT('!') || C == TEXT('"') || C == TEXT('(') || C == TEXT(')') ||
				C == TEXT('<') || C == TEXT('>') || C == TEXT(',') ||
				(C == TEXT('&') && Length + 1 < Cursor.Len() && Cursor[Length + 1] == TEXT('&')) ||
				(C == TEXT('|') && Length + 1 < Cursor.Len() && Cursor[Length + 1] == TEXT('|')) ||
				(C == TEXT(':') && Length + 1 < Cursor.Len() && Cursor[Length + 1] == TEXT(':')))
			{
				break;
			}
			++Length;
		}
		TokenValue = Cursor.Left(Length);
		Cursor = Cursor.Mid(Length);
		TokenType = EToken::Word;
		return EToken::Word;
	}
	return TokenType;
}

} // namespace UE::Mass

#endif // WITH_MASS_EXPRESSION_SERIALIZATION
