// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AITestsCommon.h"
#include "MassElementExpression.h"
#include "MassEntityTestTypes.h"

// Shared element type aliases, helpers, and assertion utilities used by all three
// MassElementExpression test files.  Include this header inside the test namespace
// and add `using namespace MassElementExpressionTestCommon;` to bring it into scope.
namespace MassElementExpressionTestCommon
{
	using namespace UE::Mass;

	using ElemA = TMassElement<FTestFragment_Float>;
	using ElemB = TMassElement<FTestFragment_Int>;
	using ElemC = TMassElement<FTestFragment_Bool>;
	using ElemD = TMassElement<FTestFragment_Large>;
	using ElemE = TMassElement<FTestFragment_EntityHandle>;

	// Builds an available-type set from a variadic list of UScriptStruct types.
	template<typename... TStructTypes>
	TArray<TWeakObjectPtr<const UScriptStruct>> MakeAvailable();

	// Converts a TBitArray bit reference to bool without relying on implicit conversion.
	template<typename AllocatorType>
	bool IsBitSet(const TBitArray<AllocatorType>& Mask, int32 Index);

	// Asserts that Expr's token sequence exactly matches Expected; records every mismatch.
	bool VerifyTokenSequence(FAutomationTestBase& Test, const FMassExpression& Expr, TConstArrayView<EMassExpressionToken> Expected);

	// Asserts that the element type at each index matches the corresponding UScriptStruct pointer.
	bool VerifyElementTypes(FAutomationTestBase& Test, const FMassExpression& Expr, TConstArrayView<const UScriptStruct*> Expected);
}

#include "MassElementExpressionTestCommon.inl"
