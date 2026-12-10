// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Framework/Text/SyntaxHighlighterTextLayoutMarshaller.h"
#include "Framework/Text/SyntaxTokenizer.h"
#include "Framework/Text/TextLayout.h"

/**
 * Syntax highlighting for Verse text.
 *
 * Token classification follows roughly the Verse Monarch grammar used by VS Code. Unlike the HLSL
 * highlighter, parse state (strings, string interpolation, nested block comments, indented comments)
 * carries across lines, matching the grammar's behavior for unterminated constructs.
 */
class FVerseSyntaxHighlighterMarshaller : public FSyntaxHighlighterTextLayoutMarshaller
{
public:

	struct FSyntaxTextStyle
	{
		/** Default token (whitespace, unclassified characters). */
		FTextBlockStyle NormalTextStyle;
		/** comment.line: '# ...' to end of line. */
		FTextBlockStyle LineCommentTextStyle;
		/** comment.block: '<# ... #>', nestable, and indented comments: '<#>' to end of line plus any following lines indented deeper. */
		FTextBlockStyle BlockCommentTextStyle;
		/** constant.language.path: '/Verse.org/Native', '/localhost/project'. */
		FTextBlockStyle PathTextStyle;
		/** keyword.declaration: var, set, ref, of, where, ... */
		FTextBlockStyle DeclarationKeywordTextStyle;
		/** keyword.control: return, yield, break, continue. */
		FTextBlockStyle ControlKeywordTextStyle;
		/** keyword.operator.logical: and, or, not. */
		FTextBlockStyle LogicalOperatorTextStyle;
		/** type keywords: int, class, rational, ... */
		FTextBlockStyle TypeKeywordTextStyle;
		/** entity.name.function: an identifier being defined ('Name :=', 'Name:type', 'Name(...)<spec>:'). */
		FTextBlockStyle DefinitionTextStyle;
		/** variable: any other identifier, including block macros such as 'if' and 'class'. */
		FTextBlockStyle VariableTextStyle;
		/** punctuation.definition.tag: specifiers '<public>' and the punctuation ':=', ':', '=', '.', ',', ';', '@', '&', '~'. */
		FTextBlockStyle PunctuationTextStyle;
		/** constant.numeric: decimal, float and hex literals. */
		FTextBlockStyle NumberTextStyle;
		/** string.quoted.single: char literals 'a' and 0o/0u numeric literals. */
		FTextBlockStyle CharacterTextStyle;
		/** keyword.other.unit: the '%' or identifier suffix of a number, e.g. the 'm' in '2.5m'. */
		FTextBlockStyle UnitTextStyle;
		/** string.quoted.double: string contents and delimiters. */
		FTextBlockStyle StringTextStyle;
		/** constant.character.escape: '\n' style escapes and the braces of a string interpolation. */
		FTextBlockStyle EscapeTextStyle;
		/** invalid: malformed char literals. */
		FTextBlockStyle InvalidTextStyle;
		/** delimiter.bracket: '{' '}' */
		FTextBlockStyle BraceTextStyle;
		/** delimiter.array: '[' ']' */
		FTextBlockStyle BracketTextStyle;
		/** delimiter.parenthesis: '(' ')' */
		FTextBlockStyle ParenthesisTextStyle;
		/** keyword.operator: '+', '->', '<=', ... */
		FTextBlockStyle OperatorTextStyle;
	};

	static UNREALED_API TSharedRef<FVerseSyntaxHighlighterMarshaller> Create(const FSyntaxTextStyle& InSyntaxTextStyle);

	/** Builds a style set from the "SyntaxHighlight.Verse.*" styles registered with FAppStyle. */
	static UNREALED_API FSyntaxTextStyle GetDefaultSyntaxTextStyle();

protected:

	/** Lexical context the parser is in; nested contexts (interpolation inside a string, comment inside a string) form a stack. */
	enum class EParseContext : uint8
	{
		/** Top-level code. */
		Code,
		/** Code inside the braces of a string interpolation. */
		Interpolation,
		/** Inside a double-quoted string. */
		String,
		/** Inside a block comment. */
		BlockComment,
	};

	/** Parse state carried from one line to the next. */
	struct FParseState
	{
		/** Empty stack means EParseContext::Code. */
		TArray<EParseContext> ContextStack;

		/** Indentation of the line that opened the current indented comment ('<#>'), or INDEX_NONE when not in one. */
		int32 IndentedCommentIndent = INDEX_NONE;

		EParseContext GetContext() const
		{
			return ContextStack.IsEmpty() ? EParseContext::Code : ContextStack.Last();
		}
	};

	static UNREALED_API TSharedPtr<ISyntaxTokenizer> CreateTokenizer();

	UNREALED_API virtual void ParseTokens(const FString& SourceString, FTextLayout& TargetTextLayout, TArray<ISyntaxTokenizer::FTokenizedLine> TokenizedLines) override;

	UNREALED_API virtual FTextLayout::FNewLineData ProcessTokenizedLine(const ISyntaxTokenizer::FTokenizedLine& TokenizedLine, const int32& LineNumber, const FString& SourceString, FParseState& CurrentParseState);

	UNREALED_API FVerseSyntaxHighlighterMarshaller(TSharedPtr<ISyntaxTokenizer> InTokenizer, const FSyntaxTextStyle& InSyntaxTextStyle);

	/** Styles used to display the text */
	FSyntaxTextStyle SyntaxTextStyle;
};
