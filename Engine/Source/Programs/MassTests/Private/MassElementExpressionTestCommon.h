// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MassElementExpression.h"
#include "MassEntityLLTTypes.h"

#include "TestHarness.h"

// Shared element type aliases, helpers, and assertion utilities used by all the
// MassElementExpression test files. The contents are pulled into UE::Mass::LLT by the
// using-directive at the bottom of this header, so test files only need to include it.
namespace UE::Mass::LLT::MassElementExpressionTestCommon
{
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

	// Checks that Expr's token sequence exactly matches Expected; reports every mismatch.
	inline void VerifyTokenSequence(const FMassExpression& Expr, TConstArrayView<EMassExpressionToken> Expected);

	// Checks that the element type at each index matches the corresponding UScriptStruct pointer.
	inline void VerifyElementTypes(const FMassExpression& Expr, TConstArrayView<const UScriptStruct*> Expected);
}

#include "MassElementExpressionTestCommon.inl"

namespace UE::Mass::LLT
{
	using namespace MassElementExpressionTestCommon;
}
