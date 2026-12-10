// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Included by MassElementExpressionTestCommon.h - do not include directly.

namespace UE::Mass::LLT::MassElementExpressionTestCommon
{
	template<typename... TStructTypes>
	TArray<TWeakObjectPtr<const UScriptStruct>> MakeAvailable()
	{
		TArray<TWeakObjectPtr<const UScriptStruct>> Result;
		(Result.Add(TStructTypes::StaticStruct()), ...);
		return Result;
	}

	template<typename AllocatorType>
	bool IsBitSet(const TBitArray<AllocatorType>& Mask, int32 Index)
	{
		return static_cast<bool>(Mask[Index]);
	}

	inline void VerifyTokenSequence(const FMassExpression& Expr, TConstArrayView<EMassExpressionToken> Expected)
	{
		const TConstArrayView<EMassExpressionToken> Tokens = Expr.GetTokens();
		{
			INFO("Token count");
			CHECK(Tokens.Num() == Expected.Num());
		}

		for (int32 Index = 0; Index < FMath::Min(Tokens.Num(), Expected.Num()); ++Index)
		{
			CAPTURE(Index);
			CHECK(static_cast<int32>(Tokens[Index]) == static_cast<int32>(Expected[Index]));
		}
	}

	inline void VerifyElementTypes(const FMassExpression& Expr, TConstArrayView<const UScriptStruct*> Expected)
	{
		{
			INFO("Element count");
			CHECK(Expr.NumElements() == Expected.Num());
		}

		for (int32 Index = 0; Index < FMath::Min(Expr.NumElements(), Expected.Num()); ++Index)
		{
			CAPTURE(Index);
			const UScriptStruct* ActualType = static_cast<const FMassDefaultElementBase&>(Expr.GetElement(Index)).Type.Get();
			CHECK(ActualType == Expected[Index]);
		}
	}
}
