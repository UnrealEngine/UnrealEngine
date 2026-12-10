// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/ConvertibleTo.h"
#include "Concepts/SameAs.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "MassElementExpression.h"

#if WITH_MASS_EXPRESSION_SERIALIZATION

#define UE_API MASSCORE_API

namespace UE::Mass
{

	/**
	 * Serializes a TMassExpressionDomain expression to and from a string.
	 * Driven by FElementBase::Export and static Import on each ImportableElements type.
	 *
	 * Format examples:
	 *   "FragA && ( FragB || !FragC )"
	 *
	 * Supported operators:  &&   ||   !   (   )
	 * Whitespace:           ignored between tokens; preserved inside quoted strings "..."
	 * Tokens:               words, single-char delimiters (< > ( ) !), two-char operators (&& ||),
	 *                       and quoted strings "..." (including content with spaces)
	 * Nesting:              limited to 32 levels
	 *
	 * ToString -> FromString -> ToString is idempotent as long as element Export/Import
	 * produce consistent tokens.
	 *
	 * FromString rebuilds Expression from scratch via the ImportableElements type list.
	 * Each type's static Import is tried in order until one claims the first token.
	 *
	 * Import functions receive a copy of the token iterator positioned at the matched
	 * ExportKeyword token. They advance the iterator by calling Next() to consume
	 * additional tokens. If Import succeeds the caller commits the advanced copy; if it fails
	 * the copy is discarded and the original position is preserved.
	 */

	/** Token types produced by FTokenIterator::Next(). */
	enum class EToken : uint8
	{
		Word,         // any run of non-special, non-whitespace characters
		AngleOpen,    // <
		AngleClose,   // >
		ParenOpen,    // (
		ParenClose,   // )
		Not,          // !
		And,          // &&
		Or,           // ||
		QuotedString,  // "..." — TokenValue is the content between the quotes (no surrounding " chars)
		Comma,         // ,
		ColonColon,    // ::
		End,           // no more tokens
	};

	/**
	 * Lightweight token iterator for use by Import functions and the expression parser.
	 * Stores the remaining cursor, the active token type, the active token text, and
	 * the current expression-nesting depth.
	 *
	 * Tokenization rules:
	 *   - Whitespace between tokens is skipped automatically
	 *   - Single-char tokens: < > ( ) !
	 *   - Two-char tokens:    && ||
	 *   - Quoted strings:     "..." — TokenValue holds content between the quotes (no surrounding " chars)
	 *   - Words:              any run of non-special, non-whitespace characters
	 *
	 * Usage pattern in Import functions:
	 *   - It.TokenType/TokenValue hold the current token (ExportKeyword token on entry)
	 *   - Call It.Next() to advance to the next token (sets TokenType and TokenValue)
	 *   - Import functions receive a copy; if Import succeeds the caller commits that copy
	 */
	struct FTokenIterator
	{
		FStringView Cursor; // remaining input after the current token
		FStringView TokenValue; // text of the current token
		EToken TokenType = EToken::End;

		bool bSuccess = true;
		int32 Depth = 0;

		static constexpr int32 MaxDepth = 32;

		/** Reads the next token, sets TokenType and TokenValue, and returns the token type. */
		UE_API EToken Next();

	private:
		void SkipWhitespace();
	};

	/**
	 * Satisfied by any type that exposes an ExportKeyword constant and a matching static Import function.
	 * ExportKeyword must be a FStringView prefix that uniquely identifies the element in the token stream.
	 * Import receives the iterator positioned at the ExportKeyword token; it should advance the iterator
	 * past the last token of the element and return EImportResult::Success on success.
	 */
	template<typename T, typename CompileArguments, typename Builder>
	concept CMassImportableElement =
		requires { { T::ExportKeyword } -> CConvertibleTo<FStringView>; } &&
		requires(Builder& B, FTokenIterator& Iterator, const CompileArguments& Args)
		{
			{ T::Import(B, Iterator, Args) } -> CSameAs<EImportResult>;
		};

	template<typename DomainType, typename... ImportableElements>
		requires (... && CMassImportableElement<ImportableElements, typename DomainType::FExpression::FCompileArguments,
			typename DomainType::template FCollector<>>)
	struct TMassElementExpressionSerializer
	{
		using FDomain = DomainType;
		using FExpression = typename FDomain::FExpression;
		using FCompileArguments = typename FExpression::FCompileArguments;
		using FBuilder = typename FDomain::template FCollector<>;

		/** Serializes Expression to a string. Returns an empty string for an empty expression. */
		static FString ToString(const FExpression& Expression);

		/**
		 * Parses ExpressionString and rebuilds Expression through the ImportableElements type list.
		 * Returns false if the string is malformed or no element type claims a token.
		 */
		static bool FromString(FExpression& Expression, FStringView ExpressionString, const FCompileArguments& Args = FCompileArguments{});
	};

	using TMassDefaultExpressionSerializer = TMassElementExpressionSerializer<
		TMassDefaultExpressionDomain, FMassTypedElement, FMassRuntimeElement>;

} // namespace UE::Mass

#undef UE_API

#include "MassElementExpressionSerializer.inl"

#endif // WITH_MASS_EXPRESSION_SERIALIZATION
