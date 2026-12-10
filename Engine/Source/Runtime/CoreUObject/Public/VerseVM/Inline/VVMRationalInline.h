// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMIntInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMRational.h"
#include "VerseVM/VVMVerse.h"

namespace Verse
{

V_PGO_FORCEINLINE VRational::VRational(FInlineConstructionTag, FAllocationContext Context, VInt InNumerator, VInt InDenominator)
	: VHeapValue(Context, &GlobalTrivialEmergentType.Get(Context))
{
	checkSlow(!InDenominator.IsZero());

	VInt NewNumerator = InNumerator;
	VInt NewDenominator = InDenominator;

	// Reduce
	{
		VInt A = InNumerator;
		VInt B = InDenominator;

		while (!B.IsZero())
		{
			VInt Remainder = VInt::Mod(Context, A, B);
			A = B;
			B = Remainder;
		}

		NewNumerator = VInt::Div(Context, InNumerator, A);
		NewDenominator = VInt::Div(Context, InDenominator, A);
	}

	// Normalize
	if (NewDenominator.IsNegative())
	{
		NewNumerator = VInt::Neg(Context, NewNumerator);
		NewDenominator = VInt::Neg(Context, NewDenominator);
	}

	Numerator.Set(Context, NewNumerator);
	Denominator.Set(Context, NewDenominator);
}

V_PGO_FORCEINLINE VRational& VRational::NewInlined(FAllocationContext Context, VInt InNumerator, VInt InDenominator)
{
	return *new (Context.AllocateFastCell(sizeof(VRational))) VRational(FInlineConstructionTag{}, Context, InNumerator, InDenominator);
}

} // namespace Verse
#endif // WITH_VERSE_VM
