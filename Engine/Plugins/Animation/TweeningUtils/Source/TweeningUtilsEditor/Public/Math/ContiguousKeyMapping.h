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
		int32 PreviousIndex;
		TArray<int32> Indices;
		int32 NextIndex;
		explicit FContiguousKeys(
			const TArray<FKeyHandle>& InAllKeyHandles, const TArray<FKeyPosition>& InAllKeyPositions, const TArray<int32>& ContiguousKeyIndices
			);
	};

	// All the selected keys in a row for a particular curve and pointers to all of the keys
	struct FContiguousKeysArray
	{
		TArray<FKeyHandle> AllKeyHandles;
		TArray<FKeyPosition> AllKeyPositions;

		TArray<FContiguousKeys> KeysArray;

		explicit FContiguousKeysArray(const TArray<FKeyHandle>& InAllKeyHandle, const TArray<FKeyPosition>& InAllKeyPositions);
		void Add(const TArray<int32>& ContiguousKeyIndices);
	};

	FContiguousKeyMapping() = default;
	explicit FContiguousKeyMapping(const FCurveEditor& InCurveEditor);

	/** Appends keys from the given curve.*/
	void Append(const FCurveEditor& InCurveEditor, const FCurveModelID& InCurveId, TConstArrayView<FKeyHandle> InKeysToBlend);

	TMap<FCurveModelID, FContiguousKeysArray> KeyMap;
};
}
