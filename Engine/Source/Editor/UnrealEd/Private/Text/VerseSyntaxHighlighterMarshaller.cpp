// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Text/VerseSyntaxHighlighterMarshaller.h"

#include "Containers/StringView.h"
#include "Framework/Text/IRun.h"
#include "Framework/Text/ISlateRun.h"
#include "Framework/Text/SlateTextRun.h"
#include "Framework/Text/TextLayout.h"
#include "Misc/Char.h"
#include "Styling/AppStyle.h"
#include "Styling/ISlateStyle.h"
#include "Text/VerseSyntaxTokenizer.h"
#include "Text/WhiteSpaceTextRun.h"

namespace 
{
	/**
	 * Decides whether the identifier ending at IdentifierEnd is the name being defined, i.e. is followed by
	 * optional specifiers, an optional parameter list, optional specifiers, and then ':' or ':='.
	 * A ':' that ends the line (or is only followed by a comment) does not count; that is the block-opening
	 * colon of a macro such as 'module:' rather than a definition.
	 */
	bool IsDefinitionIdentifier(const FString& Source, int32 IdentifierEnd, int32 LineEnd)
	{
		int32 Pos = IdentifierEnd;

		auto SkipWhitespace = [&Source, &Pos, LineEnd]()
		{
			while (Pos < LineEnd && TChar<TCHAR>::IsWhitespace(Source[Pos]))
			{
				Pos++;
			}
		};

		// <public>, <decides><transacts>: no nested angle brackets, '#' or '=' inside
		auto SkipSpecifiers = [&Source, &Pos, LineEnd, &SkipWhitespace]() -> bool
		{
			while (Pos < LineEnd && Source[Pos] == TEXT('<'))
			{
				Pos++;
				while (Pos < LineEnd && Source[Pos] != TEXT('>'))
				{
					const TCHAR Char = Source[Pos];
					if (Char == TEXT('<') || Char == TEXT('#') || Char == TEXT('='))
					{
						return false;
					}
					Pos++;
				}
				if (Pos >= LineEnd)
				{
					return false;
				}
				Pos++;
				SkipWhitespace();
			}
			return true;
		};

		SkipWhitespace();
		if (!SkipSpecifiers())
		{
			return false;
		}

		// (X:float, Y:float): no nested parentheses
		if (Pos < LineEnd && Source[Pos] == TEXT('('))
		{
			Pos++;
			while (Pos < LineEnd && Source[Pos] != TEXT(')'))
			{
				if (Source[Pos] == TEXT('('))
				{
					return false;
				}
				Pos++;
			}
			if (Pos >= LineEnd)
			{
				return false;
			}
			Pos++;
			SkipWhitespace();
		}

		if (!SkipSpecifiers())
		{
			return false;
		}

		if (Pos >= LineEnd || Source[Pos] != TEXT(':'))
		{
			return false;
		}
		Pos++;

		if (Pos < LineEnd && Source[Pos] == TEXT(')'))
		{
			return false;
		}

		SkipWhitespace();
		const bool bIsIndentedCommentOpener = Pos + 2 < LineEnd && Source[Pos] == TEXT('<') && Source[Pos + 1] == TEXT('#') && Source[Pos + 2] == TEXT('>');
		return Pos < LineEnd && Source[Pos] != TEXT('#') && !bIsIndentedCommentOpener;
	}

	/** Number of leading whitespace characters on the line. Equals the line length for a blank line. */
	int32 GetLineIndent(const FString& Source, const FTextRange& LineRange)
	{
		int32 Pos = LineRange.BeginIndex;
		while (Pos < LineRange.EndIndex && TChar<TCHAR>::IsWhitespace(Source[Pos]))
		{
			Pos++;
		}
		return Pos - LineRange.BeginIndex;
	}

	bool IsValidCharLiteral(FStringView Text)
	{
		if (Text.Len() == 3)
		{
			return Text[1] != TEXT('\'') && Text[1] != TEXT('\\') && Text[2] == TEXT('\'');
		}
		if (Text.Len() == 4)
		{
			return Text[1] == TEXT('\\') && Text[3] == TEXT('\'');
		}
		return false;
	}

	bool IsSpecifier(FStringView Text)
	{
		return Text.Len() > 1 && Text[0] == TEXT('<') && Text[Text.Len() - 1] == TEXT('>') && !UE::VerseSyntaxHighlighter::Private::IsOperator(Text);
	}
}

TSharedRef<FVerseSyntaxHighlighterMarshaller> FVerseSyntaxHighlighterMarshaller::Create(const FSyntaxTextStyle& InSyntaxTextStyle)
{
	return MakeShareable(new FVerseSyntaxHighlighterMarshaller(CreateTokenizer(), InSyntaxTextStyle));
}

FVerseSyntaxHighlighterMarshaller::FSyntaxTextStyle FVerseSyntaxHighlighterMarshaller::GetDefaultSyntaxTextStyle()
{
	const ISlateStyle& Style = FAppStyle::Get();

	FSyntaxTextStyle SyntaxStyle;
	SyntaxStyle.NormalTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Normal");
	SyntaxStyle.LineCommentTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.LineComment");
	SyntaxStyle.BlockCommentTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.BlockComment");
	SyntaxStyle.PathTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Path");
	SyntaxStyle.DeclarationKeywordTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.DeclarationKeyword");
	SyntaxStyle.ControlKeywordTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.ControlKeyword");
	SyntaxStyle.LogicalOperatorTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.LogicalOperator");
	SyntaxStyle.TypeKeywordTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Type");
	SyntaxStyle.DefinitionTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Definition");
	SyntaxStyle.VariableTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Variable");
	SyntaxStyle.PunctuationTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Punctuation");
	SyntaxStyle.NumberTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Number");
	SyntaxStyle.CharacterTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Character");
	SyntaxStyle.UnitTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Unit");
	SyntaxStyle.StringTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.String");
	SyntaxStyle.EscapeTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Escape");
	SyntaxStyle.InvalidTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Invalid");
	SyntaxStyle.BraceTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Brace");
	SyntaxStyle.BracketTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Bracket");
	SyntaxStyle.ParenthesisTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Parenthesis");
	SyntaxStyle.OperatorTextStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.Verse.Operator");
	return SyntaxStyle;
}

TSharedPtr<ISyntaxTokenizer> FVerseSyntaxHighlighterMarshaller::CreateTokenizer()
{
	return FVerseSyntaxTokenizer::Create();
}

void FVerseSyntaxHighlighterMarshaller::ParseTokens(const FString& SourceString, FTextLayout& TargetTextLayout, TArray<ISyntaxTokenizer::FTokenizedLine> TokenizedLines)
{
	TArray<FTextLayout::FNewLineData> LinesToAdd;
	LinesToAdd.Reserve(TokenizedLines.Num());

	// Parse the tokens, generating the styled runs for each line
	int32 LineNo = 0;
	FParseState ParseState;
	for (const ISyntaxTokenizer::FTokenizedLine& TokenizedLine : TokenizedLines)
	{
		LinesToAdd.Add(ProcessTokenizedLine(TokenizedLine, LineNo, SourceString, ParseState));
		LineNo++;
	}

	TargetTextLayout.AddLines(LinesToAdd);
}

FTextLayout::FNewLineData FVerseSyntaxHighlighterMarshaller::ProcessTokenizedLine(const ISyntaxTokenizer::FTokenizedLine& TokenizedLine, const int32& LineNumber, const FString& SourceString, FParseState& ParseState)
{
	using namespace UE::VerseSyntaxHighlighter::Private;

	TSharedRef<FString> ModelString = MakeShareable(new FString());
	TArray<TSharedRef<IRun>> Runs;

	// A '#' comment runs to the end of the line, so unlike the other contexts it is not part of the carried state.
	bool bInLineComment = false;

	// An indented comment swallows blank lines and every line indented deeper than the line holding its '<#>'.
	// The first line that is not ends it. Anything nested inside, including another '<#>', is just comment text.
	bool bInIndentedComment = false;
	if (ParseState.IndentedCommentIndent != INDEX_NONE)
	{
		const int32 LineIndent = GetLineIndent(SourceString, TokenizedLine.Range);
		const bool bIsBlankLine = LineIndent == TokenizedLine.Range.Len();
		if (bIsBlankLine || LineIndent > ParseState.IndentedCommentIndent)
		{
			bInIndentedComment = true;
		}
		else
		{
			ParseState.IndentedCommentIndent = INDEX_NONE;
		}
	}

	// End offset of the decimal number just seen; an identifier or '%' starting exactly there is its unit.
	int32 UnitAnchorEnd = INDEX_NONE;

	for (const ISyntaxTokenizer::FToken& Token : TokenizedLine.Tokens)
	{
		const FString TokenText = SourceString.Mid(Token.Range.BeginIndex, Token.Range.Len());

		const FTextRange ModelRange(ModelString->Len(), ModelString->Len() + TokenText.Len());
		ModelString->Append(TokenText);

		FRunInfo RunInfo(TEXT("SyntaxHighlight.Verse.Normal"));
		FTextBlockStyle TextBlockStyle = SyntaxTextStyle.NormalTextStyle;

		const bool bIsWhitespace = FStringView(TokenText).TrimEnd().IsEmpty();
		if (!bIsWhitespace)
		{
			const bool bIsUnit = Token.Range.BeginIndex == UnitAnchorEnd;
			UnitAnchorEnd = INDEX_NONE;

			const EParseContext Context = ParseState.GetContext();

			if (bInIndentedComment)
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.BlockComment");
				TextBlockStyle = SyntaxTextStyle.BlockCommentTextStyle;
			}
			else if (bInLineComment)
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.LineComment");
				TextBlockStyle = SyntaxTextStyle.LineCommentTextStyle;
			}
			else if (Context == EParseContext::BlockComment)
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.BlockComment");
				TextBlockStyle = SyntaxTextStyle.BlockCommentTextStyle;

				if (TokenText == TEXT("<#"))
				{
					ParseState.ContextStack.Push(EParseContext::BlockComment);
				}
				else if (TokenText == TEXT("#>"))
				{
					ParseState.ContextStack.Pop();
				}
			}
			else if (Context == EParseContext::String)
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.String");
				TextBlockStyle = SyntaxTextStyle.StringTextStyle;

				if (TokenText == TEXT("{"))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Escape");
					TextBlockStyle = SyntaxTextStyle.EscapeTextStyle;
					ParseState.ContextStack.Push(EParseContext::Interpolation);
				}
				else if (TokenText == TEXT("\""))
				{
					ParseState.ContextStack.Pop();
				}
				else if (TokenText == TEXT("<#"))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.BlockComment");
					TextBlockStyle = SyntaxTextStyle.BlockCommentTextStyle;
					ParseState.ContextStack.Push(EParseContext::BlockComment);
				}
				else if (TokenText[0] == TEXT('\\') && TokenText.Len() == 2)
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Escape");
					TextBlockStyle = SyntaxTextStyle.EscapeTextStyle;
				}
			}
			else if (TokenText == TEXT("<#"))
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.BlockComment");
				TextBlockStyle = SyntaxTextStyle.BlockCommentTextStyle;
				ParseState.ContextStack.Push(EParseContext::BlockComment);
			}
			else if (TokenText[0] == TEXT('#'))
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.LineComment");
				TextBlockStyle = SyntaxTextStyle.LineCommentTextStyle;
				bInLineComment = true;
			}
			else if (TokenText == TEXT("\""))
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.String");
				TextBlockStyle = SyntaxTextStyle.StringTextStyle;
				ParseState.ContextStack.Push(EParseContext::String);
			}
			else if (TokenText == TEXT("<#>"))
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.BlockComment");
				TextBlockStyle = SyntaxTextStyle.BlockCommentTextStyle;
				bInIndentedComment = true;
				ParseState.IndentedCommentIndent = GetLineIndent(SourceString, TokenizedLine.Range);
			}
			else if (Context == EParseContext::Interpolation && (TokenText == TEXT("{") || TokenText == TEXT("}")))
			{
				RunInfo.Name = TEXT("SyntaxHighlight.Verse.Escape");
				TextBlockStyle = SyntaxTextStyle.EscapeTextStyle;
				if (TokenText == TEXT("{"))
				{
					ParseState.ContextStack.Push(EParseContext::Interpolation);
				}
				else
				{
					ParseState.ContextStack.Pop();
				}
			}
			else if (Token.Type == ISyntaxTokenizer::ETokenType::Syntax)
			{
				const TCHAR FirstChar = TokenText[0];

				if (bIsUnit && (TokenText == TEXT("%") || IsIdentifierStart(FirstChar)))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Unit");
					TextBlockStyle = SyntaxTextStyle.UnitTextStyle;
				}
				else if (IsIdentifierStart(FirstChar))
				{
					const EKeywordKind KeywordKind = GetKeywordKind(TokenText);
					const bool bIsDefinition = IsDefinitionIdentifier(SourceString, Token.Range.EndIndex, TokenizedLine.Range.EndIndex);

					if (KeywordKind == EKeywordKind::Declaration)
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.DeclarationKeyword");
						TextBlockStyle = SyntaxTextStyle.DeclarationKeywordTextStyle;
					}
					else if (bIsDefinition && KeywordKind != EKeywordKind::BlockMacro)
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.Definition");
						TextBlockStyle = SyntaxTextStyle.DefinitionTextStyle;
					}
					else if (!bIsDefinition && KeywordKind == EKeywordKind::Control)
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.ControlKeyword");
						TextBlockStyle = SyntaxTextStyle.ControlKeywordTextStyle;
					}
					else if (!bIsDefinition && KeywordKind == EKeywordKind::Logical)
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.LogicalOperator");
						TextBlockStyle = SyntaxTextStyle.LogicalOperatorTextStyle;
					}
					else if (!bIsDefinition && KeywordKind == EKeywordKind::Type)
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.Type");
						TextBlockStyle = SyntaxTextStyle.TypeKeywordTextStyle;
					}
					else
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.Variable");
						TextBlockStyle = SyntaxTextStyle.VariableTextStyle;
					}
				}
				else if (TChar<TCHAR>::IsDigit(FirstChar))
				{
					const bool bIsCharacterLiteral = TokenText.Len() > 2 && FirstChar == TEXT('0') && (TokenText[1] == TEXT('o') || TokenText[1] == TEXT('u'));
					if (bIsCharacterLiteral)
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.Character");
						TextBlockStyle = SyntaxTextStyle.CharacterTextStyle;
					}
					else
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.Number");
						TextBlockStyle = SyntaxTextStyle.NumberTextStyle;

						const bool bIsHex = TokenText.Len() > 2 && FirstChar == TEXT('0') && TokenText[1] == TEXT('x');
						if (!bIsHex)
						{
							UnitAnchorEnd = Token.Range.EndIndex;
						}
					}
				}
				else if (FirstChar == TEXT('\''))
				{
					if (IsValidCharLiteral(TokenText))
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.Character");
						TextBlockStyle = SyntaxTextStyle.CharacterTextStyle;
					}
					else
					{
						RunInfo.Name = TEXT("SyntaxHighlight.Verse.Invalid");
						TextBlockStyle = SyntaxTextStyle.InvalidTextStyle;
					}
				}
				// Make sure to match operators before paths, so that we can catch '/=' before
				// it gets mis-identified.
				else if (IsOperator(TokenText))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Operator");
					TextBlockStyle = SyntaxTextStyle.OperatorTextStyle;
				}
				else if (FirstChar == TEXT('/') && TokenText.Len() > 1)
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Path");
					TextBlockStyle = SyntaxTextStyle.PathTextStyle;
				}
				else if (IsSpecifier(TokenText) || IsPunctuation(TokenText))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Punctuation");
					TextBlockStyle = SyntaxTextStyle.PunctuationTextStyle;
				}
				else if (TokenText == TEXT("{") || TokenText == TEXT("}"))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Brace");
					TextBlockStyle = SyntaxTextStyle.BraceTextStyle;
				}
				else if (TokenText == TEXT("[") || TokenText == TEXT("]"))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Bracket");
					TextBlockStyle = SyntaxTextStyle.BracketTextStyle;
				}
				else if (TokenText == TEXT("(") || TokenText == TEXT(")"))
				{
					RunInfo.Name = TEXT("SyntaxHighlight.Verse.Parenthesis");
					TextBlockStyle = SyntaxTextStyle.ParenthesisTextStyle;
				}
			}

			TSharedRef<ISlateRun> Run = FSlateTextRun::Create(RunInfo, ModelString, TextBlockStyle, ModelRange);
			Runs.Add(Run);
		}
		else
		{
			UnitAnchorEnd = INDEX_NONE;
			RunInfo.Name = TEXT("SyntaxHighlight.Verse.WhiteSpace");
			TSharedRef<ISlateRun> Run = FWhiteSpaceTextRun::Create(RunInfo, ModelString, TextBlockStyle, ModelRange, 4);
			Runs.Add(Run);
		}
	}

	return FTextLayout::FNewLineData(MoveTemp(ModelString), MoveTemp(Runs));
}

FVerseSyntaxHighlighterMarshaller::FVerseSyntaxHighlighterMarshaller(TSharedPtr<ISyntaxTokenizer> InTokenizer, const FSyntaxTextStyle& InSyntaxTextStyle) :
	FSyntaxHighlighterTextLayoutMarshaller(MoveTemp(InTokenizer))
	, SyntaxTextStyle(InSyntaxTextStyle)
{
}
