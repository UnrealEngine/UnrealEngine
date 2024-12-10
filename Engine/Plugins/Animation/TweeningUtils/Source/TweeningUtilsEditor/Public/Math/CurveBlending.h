// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContiguousKeyMapping.h"
#include "CurveDataAbstraction.h"
#include "CurveEditor.h"
#include "CurveModel.h"
#include "Math/KeyBlendInfo.h"

#include <type_traits>

namespace UE::TweeningUtilsEditor
{
/**
 * Invokes callback InDoBlend on all keys in InKeySelection.
 *
 * @note This function will call Modify on each curve.
 * 
 * @param InBlendValue The blend value to pass to InDoBlend
 * @param InCurveEditor Used to look up curves.
 * @param InKeySelection The selection to blend
 * @param InDoBlend	Does the blending
 * @return Whether InDoBlend was invokes at least once.
 */
template<typename TCallback> requires std::is_invocable_r_v<double, TCallback, const FKeyBlendInfo&>
bool BlendCurves(float InBlendValue, const FCurveEditor& InCurveEditor, const FContiguousKeyMapping& InKeySelection, TCallback&& InDoBlend);
}

namespace UE::TweeningUtilsEditor
{
template<typename TCallback> requires std::is_invocable_r_v<double, TCallback, const FKeyBlendInfo&>
bool BlendCurves(float InBlendValue, const FCurveEditor& InCurveEditor, const FContiguousKeyMapping& InKeySelection, TCallback&& InDoBlend)
{
	bool bDidBlend = false;
	
	TArray<FKeyHandle> KeyHandles;
	TArray<FKeyPosition> KeyPositions;
	for (const TPair<FCurveModelID, FContiguousKeyMapping::FContiguousKeysArray>& KeysArray : InKeySelection.KeyMap)
	{
		if (FCurveModel* Curve = InCurveEditor.FindCurve(KeysArray.Key))
		{
			Curve->Modify();
			for (const FContiguousKeyMapping::FContiguousKeys& Keys : KeysArray.Value.KeysArray)
			{
				const int32 PreviousIndex = Keys.PreviousIndex != INDEX_NONE ? Keys.PreviousIndex : Keys.Indices[0];
				const double PreviousTime = KeysArray.Value.AllKeyPositions[PreviousIndex].InputValue;
				const double PreviousValue = KeysArray.Value.AllKeyPositions[PreviousIndex].OutputValue;
				const int32 NextIndex = Keys.NextIndex != INDEX_NONE ? Keys.NextIndex : Keys.Indices[Keys.Indices.Num() - 1];
				const double NextTime = KeysArray.Value.AllKeyPositions[NextIndex].InputValue;
				const double NextValue = KeysArray.Value.AllKeyPositions[NextIndex].OutputValue;

				const int32 NumIndices = Keys.Indices.Num();
				KeyHandles.SetNum(NumIndices);
				KeyPositions.SetNum(NumIndices);
				const double FirstValue = KeysArray.Value.AllKeyPositions[Keys.Indices[0]].OutputValue;
				const double LastValue = KeysArray.Value.AllKeyPositions[Keys.Indices[Keys.Indices.Num() -1]].OutputValue;
				FKeyBlendInfo BlendStruct(KeysArray.Value.AllKeyPositions, Keys.Indices);
				int32 CurrentIndex = 0;
				for (int32 Index = 0; Index < NumIndices; ++Index)
				{
					const int32& KeyIndex = Keys.Indices[Index];
					KeyHandles[Index] = KeysArray.Value.AllKeyHandles[KeyIndex];
					const double CurrentValue = KeysArray.Value.AllKeyPositions[KeyIndex].OutputValue;
					const double CurrentTime = KeysArray.Value.AllKeyPositions[KeyIndex].InputValue;
					BlendStruct.SetValues(
						PreviousTime, PreviousValue, CurrentTime, CurrentValue,
						NextTime, NextValue, InBlendValue, FirstValue, LastValue, CurrentIndex
						);
					++CurrentIndex;

					const double NewValue = InDoBlend(BlendStruct);
					KeyPositions[Index] = FKeyPosition(KeysArray.Value.AllKeyPositions[KeyIndex].InputValue, NewValue);
				}
				Curve->SetKeyPositions(KeyHandles, KeyPositions);
				bDidBlend = true;
			}
		}
	}

	return bDidBlend;
}
}
