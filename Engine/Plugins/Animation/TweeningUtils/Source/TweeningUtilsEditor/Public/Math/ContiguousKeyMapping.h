// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveDataAbstraction.h"
#include "CurveEditorTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"

class FCurveEditor;

namespace UE::TweeningUtilsEditor
{
/** Data structure for use by BlendCurves. */
struct TWEENINGUTILSEDITOR_API FContiguousKeyMapping
{
	// Set of keys in a row
	struct FContiguousKeys
	{
		/** Indices of keys to blend */
		const TArray<int32> Indices;
		/** The index of the key before Indices[0]. INDEX_NONE if there is no previous key. */
		const int32 PreviousIndex = INDEX_NONE;
		/** The index of the key after Indidces' last element. INDEX_NONE if there is no next key. */
		const int32 NextIndex = INDEX_NONE;
		
		explicit FContiguousKeys(
			const TArray<FKeyHandle>& InAllKeyHandles, const TArray<FVector2d>& InAllKeyPositions, const TArray<int32>& ContiguousKeyIndices
			);
	};

	// All the selected keys in a row for a particular curve and pointers to all of the keys
	struct FContiguousKeysArray
	{
		const TArray<FKeyHandle> AllKeyHandles;
		const TArray<FVector2d> AllKeyPositions;

		/**
		 * The user selected keys split up into consecutive ranges.
		 * 
		 * Let 'x' denote keys selected by the user and '.' keys not selected.
		 * Suppose the user selection was '.xx...xxx.', i.e. the user selected keys and then shift+selected additional keys somewhere else on the curve.
		 * Then this array would contain indices of the two ranges 'xx' and 'xxx' is not a blendable range.
		 */
		TArray<FContiguousKeys> KeysArray;

		explicit FContiguousKeysArray(const TArray<FKeyHandle>& InAllKeyHandle, const TArray<FVector2d>& InAllKeyPositions);
		void Add(const TArray<int32>& ContiguousKeyIndices);
	};

	FContiguousKeyMapping() = default;
	explicit FContiguousKeyMapping(const FCurveEditor& InCurveEditor);

	/** Appends keys from the given curve.*/
	void Append(const FCurveEditor& InCurveEditor, const FCurveModelID& InCurveId, TConstArrayView<FKeyHandle> InKeysToBlend);

	TMap<FCurveModelID, FContiguousKeysArray> KeyMap;
};
}
