// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "HAL/PlatformCrt.h"
#include "Misc/ExpressionParserTypes.h"
#include "Templates/ValueOrError.h"

/** An expression parser, responsible for lexing, compiling, and evaluating expressions.
 *	The parser supports 3 functions:
 *		1. Lexing the expression into a set of user defined tokens,
 *		2. Compiling the tokenized expression to an efficient reverse-polish execution order,
 *		3. Evaluating the compiled tokens
 *
 *  See ExpressionParserExamples.cpp for example usage.
 */

namespace ExpressionParser
{
	template <typename CharType>
	using TLexResultType = TValueOrError<TArray<TExpressionToken<CharType>>, FExpressionError>;

	template <typename CharType>
	using TCompileResultType = TValueOrError<TArray<TCompiledToken<CharType>>, FExpressionError>;

	using LexResultType = TLexResultType<TCHAR>;
	using CompileResultType = TCompileResultType<TCHAR>;

	/** Lex the specified string, using the specified grammar */
	template <typename CharType>
	CORE_API TLexResultType<CharType> Lex(const CharType* InExpression, const TTokenDefinitions<CharType>& TokenDefinitions);

	/** Compile the specified expression into an array of Reverse-Polish order nodes for evaluation, according to our grammar definition */
	template <typename CharType>
	CORE_API TCompileResultType<CharType> Compile(const CharType* InExpression, const TTokenDefinitions<CharType>& TokenDefinitions, const FExpressionGrammar& InGrammar);

	/** Compile the specified tokens into an array of Reverse-Polish order nodes for evaluation, according to our grammar definition */
	template <typename CharType>
	CORE_API TCompileResultType<CharType> Compile(TArray<TExpressionToken<CharType>> InTokens, const FExpressionGrammar& InGrammar);

	/** Evaluate the specified expression using the specified token definitions, grammar definition, and evaluation environment */
	template <typename CharType>
	CORE_API FExpressionResult Evaluate(const CharType* InExpression, const TTokenDefinitions<CharType>& InTokenDefinitions, const FExpressionGrammar& InGrammar, const TIOperatorEvaluationEnvironment<CharType>& InEnvironment);

	/** Evaluate the specified pre-compiled tokens using an evaluation environment */
	template <typename CharType>
	CORE_API FExpressionResult Evaluate(const TArray<TCompiledToken<CharType>>& CompiledTokens, const TIOperatorEvaluationEnvironment<CharType>& InEnvironment);

	/** Templated versions of evaluation functions used when passing a specific jump table and context */
	template <typename CharType, typename ContextType>
	FExpressionResult Evaluate(const CharType* InExpression, const TTokenDefinitions<CharType>& InTokenDefinitions, const FExpressionGrammar& InGrammar,	const TOperatorJumpTable<ContextType>& InJumpTable, const ContextType* InContext = nullptr)
	{
		TOperatorEvaluationEnvironment<ContextType> Env(InJumpTable, InContext);
		return Evaluate(InExpression, InTokenDefinitions, InGrammar, Env);
	}

	template<typename ContextType>
	FExpressionResult Evaluate(const TArray<FCompiledToken>& CompiledTokens, const TOperatorJumpTable<ContextType>& InJumpTable, const ContextType* InContext = nullptr)
	{
		TOperatorEvaluationEnvironment<ContextType> Env(InJumpTable, InContext);
		return Evaluate(CompiledTokens, Env);
	}

	extern template CORE_API TLexResultType<ANSICHAR> Lex<ANSICHAR>(const ANSICHAR* InExpression, const TTokenDefinitions<ANSICHAR>& TokenDefinitions);
	extern template CORE_API TLexResultType<UTF8CHAR> Lex<UTF8CHAR>(const UTF8CHAR* InExpression, const TTokenDefinitions<UTF8CHAR>& TokenDefinitions);
	extern template CORE_API TLexResultType<WIDECHAR> Lex<WIDECHAR>(const WIDECHAR* InExpression, const TTokenDefinitions<WIDECHAR>& TokenDefinitions);

	extern template CORE_API TCompileResultType<ANSICHAR> Compile<ANSICHAR>(const ANSICHAR* InExpression, const TTokenDefinitions<ANSICHAR>& TokenDefinitions, const FExpressionGrammar& InGrammar);
	extern template CORE_API TCompileResultType<UTF8CHAR> Compile<UTF8CHAR>(const UTF8CHAR* InExpression, const TTokenDefinitions<UTF8CHAR>& TokenDefinitions, const FExpressionGrammar& InGrammar);
	extern template CORE_API TCompileResultType<WIDECHAR> Compile<WIDECHAR>(const WIDECHAR* InExpression, const TTokenDefinitions<WIDECHAR>& TokenDefinitions, const FExpressionGrammar& InGrammar);

	extern template CORE_API TCompileResultType<ANSICHAR> Compile<ANSICHAR>(TArray<TExpressionToken<ANSICHAR>> InTokens, const FExpressionGrammar& InGrammar);
	extern template CORE_API TCompileResultType<UTF8CHAR> Compile<UTF8CHAR>(TArray<TExpressionToken<UTF8CHAR>> InTokens, const FExpressionGrammar& InGrammar);
	extern template CORE_API TCompileResultType<WIDECHAR> Compile<WIDECHAR>(TArray<TExpressionToken<WIDECHAR>> InTokens, const FExpressionGrammar& InGrammar);

	extern template CORE_API FExpressionResult Evaluate<ANSICHAR>(const ANSICHAR* InExpression, const TTokenDefinitions<ANSICHAR>& InTokenDefinitions, const FExpressionGrammar& InGrammar, const TIOperatorEvaluationEnvironment<ANSICHAR>& InEnvironment);
	extern template CORE_API FExpressionResult Evaluate<UTF8CHAR>(const UTF8CHAR* InExpression, const TTokenDefinitions<UTF8CHAR>& InTokenDefinitions, const FExpressionGrammar& InGrammar, const TIOperatorEvaluationEnvironment<UTF8CHAR>& InEnvironment);
	extern template CORE_API FExpressionResult Evaluate<WIDECHAR>(const WIDECHAR* InExpression, const TTokenDefinitions<WIDECHAR>& InTokenDefinitions, const FExpressionGrammar& InGrammar, const TIOperatorEvaluationEnvironment<WIDECHAR>& InEnvironment);

	extern template CORE_API FExpressionResult Evaluate<ANSICHAR>(const TArray<TCompiledToken<ANSICHAR>>& CompiledTokens, const TIOperatorEvaluationEnvironment<ANSICHAR>& InEnvironment);
	extern template CORE_API FExpressionResult Evaluate<UTF8CHAR>(const TArray<TCompiledToken<UTF8CHAR>>& CompiledTokens, const TIOperatorEvaluationEnvironment<UTF8CHAR>& InEnvironment);
	extern template CORE_API FExpressionResult Evaluate<WIDECHAR>(const TArray<TCompiledToken<WIDECHAR>>& CompiledTokens, const TIOperatorEvaluationEnvironment<WIDECHAR>& InEnvironment);
}
