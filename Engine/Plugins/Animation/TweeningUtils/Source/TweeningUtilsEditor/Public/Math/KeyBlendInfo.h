// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"
#include <type_traits>

namespace UE::TweeningUtilsEditor
{
/**
 * Holds information about blending consecutive range of keys; each key has a time (x) and value (y).
 * 
 * This structure describes a range of consecutive keys to blend.
 * Visually it looks like .xxxxxx., where '.'are keys that are not blended and 'x' keys that are blended.
 * There can be no gap between the keys, so '.xx.xxx.' is not a blendable range: it would need to be split up into two ranges: '.xx." and '.xxx.'.
 */
struct FKeyBlendInfo
{
	// The values are ordered by key index.
	
	/** The key right before the range of blended keys. Same as FirstBlended if there is no such key. */
	FVector2d BeforeBlendRange;

	/** The first key in the range of blended keys. */
	FVector2d FirstBlended;

	/** The key before the currently blended one. If Current is the first key, this is BeforeBlendRange. */
	FVector2d BeforeCurrent;

	/** The key currently being blended. */
	FVector2d Current;

	/** The key after the current blended one. */
	FVector2d AfterCurrent;

	/** The last key in the range of blended keys. If current is the last key, this is AfterBlendRange. */
	FVector2d LastBlended;

	/** The key right after the range of blended keys. Same as LastBlended if there is no such key. */
	FVector2d AfterBlendRange;
	
	/** The user specified value based on which to blend. Range is in [-1.0, 1.0]. */
	double BlendValue;

	explicit FKeyBlendInfo(
		const FVector2d& InBeforeBlendRange, const FVector2d& InFirstBlended,
		const FVector2d& InBeforeCurrent, const FVector2d& InCurrent, const FVector2d& InAfterCurrent,
		const FVector2d& InLastBlended, const FVector2d& InAfterBlendRange,
		double InBlendValue
		)
		: BeforeBlendRange(InBeforeBlendRange), FirstBlended(InFirstBlended)
		, BeforeCurrent(InBeforeCurrent), Current(InCurrent), AfterCurrent(InAfterCurrent)
		, LastBlended(InLastBlended), AfterBlendRange(InAfterBlendRange)
		, BlendValue(InBlendValue)
	{}

	/**
	 * Given a consecutive range of keys to blend, this moves from left to right and invokes the callback with the corresponding FKeyBlendInfo.
	 * @param InBlendValue The user specified value based on which to blend. Range is in [-1.0, 1.0]
	 * @param InBeforeBlendRange The key right before the range of blended keys
	 * @param InAfterBlendRange The key right after the range of blended keys
	 * @param InAllKeyPositions Contains the keys to blend. It can contain more keys - only the keys specified in InBlendedIndices will be blended.
	 * @param InBlendedIndices Indices of keys in InAllKeyPositions that are to be blended. It is assumed that the indices are sorted by time.
	 * @param InCallback The callback that receives the current index of InBlendedIndices (i.e. InBlendedIndices.IsValidIndex(Index)) and
	 *		the blend info for the currently blended key.
	 */
	template<typename TCallback> requires std::is_invocable_v<TCallback, int32 /*Index*/, const FKeyBlendInfo&>
	static void ForEachKey(
		double InBlendValue, const FVector2d& InBeforeBlendRange, const FVector2d& InAfterBlendRange,
		const TConstArrayView<FVector2d>& InAllKeyPositions, const TConstArrayView<int32> InBlendedIndices,
		TCallback&& InCallback
		)
	{
		check(InBlendedIndices.Num() <= InAllKeyPositions.Num()); // Indices is supposed to be a consecutive sub-range of AllKeyPositions
		const int32 NumIndices = InBlendedIndices.Num();
				
		const FVector2d& FirstBlended = InAllKeyPositions[InBlendedIndices[0]];
		const FVector2d& LastBlended = InAllKeyPositions[InBlendedIndices[InBlendedIndices.Num() -1]];
		for (int32 Index = 0; Index < NumIndices; ++Index)
		{
			const int32& KeyIndex = InBlendedIndices[Index];
			const FVector2d& Current = InAllKeyPositions[KeyIndex];
			const FVector2d& BeforeCurrent = Index > 0 ? InAllKeyPositions[InBlendedIndices[Index - 1]] : InBeforeBlendRange;
			const FVector2d& AfterCurrent = Index < InBlendedIndices.Num() - 1 ? InAllKeyPositions[InBlendedIndices[Index + 1]] : InAfterBlendRange;
					
			const FKeyBlendInfo BlendStruct(
				InBeforeBlendRange, FirstBlended,
				BeforeCurrent, Current, AfterCurrent,
				LastBlended, InAfterBlendRange,
				InBlendValue
				);

			InCallback(Index, BlendStruct);
		}
	}
};
}
