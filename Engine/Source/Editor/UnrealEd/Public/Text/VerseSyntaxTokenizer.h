// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Text/SyntaxTokenizer.h"

// Helper functions for the marshaller and the tokenizer. Not exported.
namespace UE::VerseSyntaxHighlighter::Private
{
/** Keyword classes recognized by the highlighter; mirrors the keyword groups of the Verse grammar. */
enum class EKeywordKind : uint8
{
	None,
	/** var, set, ref, and the clause words such as 'of', 'where', 'upon' */
	Declaration,
	/** return, yield, break, continue */
	Control,
	/** and, or, not */
	Logical,
	/** Macros that take a block (if, for, loop, ...) and so must not be styled as definitions. */
	BlockMacro,
	/** Types (int, float, class, etc) */
	Type,
};

/** True for symbolic operators such as '+', '->', '<=' (styled as operators). */
bool IsOperator(const FStringView Text);

/** True for the punctuation that delimits definitions: ':=', ':', '=', '.', ',' and friends (styled as punctuation). */
bool IsPunctuation(const FStringView Text);

/** True if the character can start a Verse identifier. */
bool IsIdentifierStart(TCHAR Char);

/** True if the character can continue a Verse identifier. */
bool IsIdentifierChar(TCHAR Char);

/** Returns which keyword group, if any, the given identifier belongs to. */
EKeywordKind GetKeywordKind(const FStringView Identifier);

}

/**
 * Tokenize the text based on Verse tokens.
 *
 * The tokenizer is context-free: it splits each line into the lexical atoms of the Verse grammar
 * (identifiers, numbers, paths, specifiers, char literals, operators, comment and string delimiters)
 * without knowing whether it is inside a string or comment. FVerseSyntaxHighlighterMarshaller
 * layers that state on top when it styles the tokens.
 */
class FVerseSyntaxTokenizer final : public ISyntaxTokenizer
{
public:
	/**
	 * Create a new tokenizer
	 */
	static UNREALED_API TSharedRef<FVerseSyntaxTokenizer> Create();

	virtual ~FVerseSyntaxTokenizer() override = default;

	UNREALED_API virtual void Process(TArray<FTokenizedLine>& OutTokenizedLines, const FString& Input) override;

private:
	FVerseSyntaxTokenizer();

	void TokenizeLineRanges(const FString& Input, const TArray<FTextRange>& LineRanges, TArray<FTokenizedLine>& OutTokenizedLines) const;

	/** Returns the offset at which the token ends, if it matches, otherwise zero. */
	static int32 ScanWhitespace(const FStringView Text);
	static int32 ScanCharLiteral(const FStringView Text);
	static int32 ScanPath(const FStringView Text);
	static int32 ScanIdentifier(const FStringView Text);
	static int32 ScanNumber(const FStringView Text);
	static int32 ScanSpecifier(const FStringView Text);
	int32 ScanOperator(const FStringView Text) const;

	/** Symbolic operators and punctuation, longest first so that greedy prefix matching picks '<=' over '<'. */
	TArray<FStringView> Operators;
};
