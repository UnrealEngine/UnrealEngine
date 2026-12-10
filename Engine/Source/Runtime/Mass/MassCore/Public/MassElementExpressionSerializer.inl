// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Templates/Function.h"
#include "Misc/Optional.h"

#if WITH_MASS_EXPRESSION_SERIALIZATION

#define UE_API MASSCORE_API

namespace UE::Mass
{
	namespace Private
	{
		using FExportElementCallback = TFunctionRef<void(int32 ElementIndex, FMassExpressionStream& Stream)>;

		UE_API FString ToStringImpl(TConstArrayView<EMassExpressionToken> Tokens, int32 NumElements, FExportElementCallback ExportElement);
		UE_API bool IsWhitespaceOnly(FStringView ExpressionString);
	}

	// ---------------------------------------------------------------------------
	// TMassElementExpressionSerializer
	// ---------------------------------------------------------------------------

	template<typename DomainType, typename... ImportableElements>
		requires (... && CMassImportableElement<ImportableElements, typename DomainType::FExpression::FCompileArguments, 
			typename DomainType::template FCollector<>>)
	FString TMassElementExpressionSerializer<DomainType, ImportableElements...>::ToString(const FExpression& Expression)
	{
		return Private::ToStringImpl(Expression.GetTokens(), Expression.NumElements(),
			[&Expression](int32 Index, FMassExpressionStream& Stream)
			{
				Expression.GetElement(Index).Export(Stream);
			});
	}

	// Note: element Import functions may call FindFirstObject to resolve struct names by string.
	// Callers should be aware of any constraints that imposes (e.g. the UObject registry must be
	// populated and accessible from the calling context).
	template<typename DomainType, typename... ImportableElements>
		requires (... && CMassImportableElement<ImportableElements, typename DomainType::FExpression::FCompileArguments,
			typename DomainType::template FCollector<>>)
	bool TMassElementExpressionSerializer<DomainType, ImportableElements...>::FromString(
		FExpression& Expression, FStringView ExpressionString, const FCompileArguments& Args)
	{
		if (Private::IsWhitespaceOnly(ExpressionString))
		{
			Expression = FExpression{};
			return true;
		}

		// Tries to import a single element starting at the current iterator position.
		// Each candidate receives a copy of the iterator; the first non-MatchFailure result
		// wins. On Success the main iterator is advanced to the first token after the element.
		auto TryImportToken = [&Args](FTokenIterator& It) -> TOptional<FBuilder>
		{
			FBuilder Builder;
			EImportResult Result = EImportResult::MatchFailure;
			FTokenIterator Committed = It;
			// Evaluated for side effects; the fold result is intentionally discarded.
			(void)(... || (It.TokenValue.StartsWith(ImportableElements::ExportKeyword) &&
			               (Committed = It,
			                (Result = ImportableElements::Import(Builder, Committed, Args)) != EImportResult::MatchFailure)));
			TOptional<FBuilder> Output;
			if (Result == EImportResult::Success)
			{
				It = Committed;
				Output = MoveTemp(Builder);
			}
			return Output;
		};

		// Recursive descent parser using FTokenIterator.
		// Entry/exit convention: on entry the iterator is positioned at the first token of the
		// sub-expression; on exit it is positioned at the first token AFTER the sub-expression.
		struct FParser
		{
			FTokenIterator It;
			TFunctionRef<TOptional<FBuilder>(FTokenIterator&)> TryImportToken;

			// value = {'!'} ( '(' expr ')' | element_token )
			TOptional<FBuilder> ParseValue()
			{
				int32 NegateCount = 0;
				while (It.TokenType == EToken::Not)
				{
					++NegateCount;
					It.Next();
				}

				TOptional<FBuilder> Value;
				if (It.TokenType == EToken::ParenOpen)
				{
					if (It.Depth >= FTokenIterator::MaxDepth)
					{
						It.bSuccess = false;
					}
					else
					{
						It.Next(); // consume '('
						++It.Depth;
						Value = ParseExpr();
						--It.Depth;
						if (It.TokenType == EToken::ParenClose)
						{
							It.Next(); // consume ')'
						}
						else
						{
							It.bSuccess = false;
						}
					}
				}
				else if (It.TokenType == EToken::Word)
				{
					Value = TryImportToken(It);
					if (!Value.IsSet())
					{
						It.bSuccess = false;
					}
				}
				else
				{
					It.bSuccess = false;
				}

				for (int32 NegateIndex = 0; NegateIndex < NegateCount && Value.IsSet(); ++NegateIndex)
				{
					Value = !MoveTemp(*Value);
				}
				if (!It.bSuccess)
				{
					Value.Reset();
				}
				return Value;
			}

			// expr = value { ('&&' | '||') value }
			TOptional<FBuilder> ParseExpr()
			{
				TOptional<FBuilder> Left = ParseValue();
				bool bContinue = Left.IsSet() && It.bSuccess;
				while (bContinue)
				{
					if (It.TokenType == EToken::And)
					{
						It.Next(); // consume '&&'
						TOptional<FBuilder> Right = ParseValue();
						if (Right.IsSet() && It.bSuccess)
						{
							Left = MoveTemp(*Left) && MoveTemp(*Right);
						}
						else
						{
							bContinue = false;
							Left.Reset();
						}
					}
					else if (It.TokenType == EToken::Or)
					{
						It.Next(); // consume '||'
						TOptional<FBuilder> Right = ParseValue();
						if (Right.IsSet() && It.bSuccess)
						{
							Left = MoveTemp(*Left) || MoveTemp(*Right);
						}
						else
						{
							bContinue = false;
							Left.Reset();
						}
					}
					else
					{
						bContinue = false;
					}
				}
				return Left;
			}
		};

		FParser Parser{FTokenIterator{ExpressionString}, TryImportToken};
		Parser.It.Next(); // prime — position at the first token
		TOptional<FBuilder> Result = Parser.ParseExpr();

		bool bSucceeded = Result.IsSet() && Parser.It.bSuccess && Parser.It.TokenType == EToken::End;
		// Token positions are stored as uint8 (max 255); the element bitmask is uint64 (max 64 elements).
		// Short-circuit on bSucceeded so Result-> is only accessed when the optional is set.
		bSucceeded =
			bSucceeded && (Result->NumElements() <= DomainType::MaxElementCount) && (Result->NumTokens() <= DomainType::MaxTokenCount);
		if (bSucceeded)
		{
			Expression = Result->Compile(Args);
		}
		return bSucceeded;
	}

} // namespace UE::Mass

#undef UE_API

#endif // WITH_MASS_EXPRESSION_SERIALIZATION
