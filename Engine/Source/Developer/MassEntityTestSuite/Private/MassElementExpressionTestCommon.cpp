// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassElementExpressionTestCommon.h"

namespace MassElementExpressionTestCommon
{
	using namespace UE::Mass;

	bool VerifyTokenSequence(FAutomationTestBase& Test, const FMassExpression& Expr, TConstArrayView<EMassExpressionToken> Expected)
	{
		const TConstArrayView<EMassExpressionToken> Tokens = Expr.GetTokens();
		bool bOK = FTestHelpers::TestEqual(FString(TEXT("Token count")), Tokens.Num(), Expected.Num(), Test);
		for (int32 Index = 0; bOK && Index < FMath::Min(Tokens.Num(), Expected.Num()); ++Index)
		{
			bOK = FTestHelpers::TestEqual(FString::Printf(TEXT("token[%d]"), Index), Tokens[Index], Expected[Index], Test);
		}
		return bOK;
	}

	bool VerifyElementTypes(FAutomationTestBase& Test, const FMassExpression& Expr, TConstArrayView<const UScriptStruct*> Expected)
	{
		bool bOK = FTestHelpers::TestEqual(FString(TEXT("Element count")), Expr.NumElements(), Expected.Num(), Test);
		for (int32 Index = 0; bOK && Index < FMath::Min(Expr.NumElements(), Expected.Num()); ++Index)
		{
			const UScriptStruct* ActualType = static_cast<const FMassDefaultElementBase&>(Expr.GetElement(Index)).Type.Get();
			bOK = FTestHelpers::TestEqual(FString::Printf(TEXT("element[%d] type"), Index), ActualType, Expected[Index], Test);
		}
		return bOK;
	}
}
