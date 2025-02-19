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
template<typename TCallback> requires std::is_invocable_r_v<double, TCallback, const TweeningUtils::FKeyBlendInfo&>
bool BlendCurves(float InBlendValue, const FCurveEditor& InCurveEditor, const FContiguousKeyMapping& InKeySelection, TCallback&& InDoBlend);
}

namespace UE::TweeningUtilsEditor
{
template<typename TCallback> requires std::is_invocable_r_v<double, TCallback, const TweeningUtils::FKeyBlendInfo&>
bool BlendCurves(float InBlendValue, const FCurveEditor& InCurveEditor, const FContiguousKeyMapping& InKeySelection, TCallback&& InDoBlend)
{
	bool bDidBlend = false;
	
	TArray<FKeyHandle> KeyHandles;
	TArray<FKeyPosition> KeyPositions;
	for (const TPair<FCurveModelID, FContiguousKeyMapping::FContiguousKeysArray>& KeysArray : InKeySelection.KeyMap)
	{
		FCurveModel* Curve = InCurveEditor.FindCurve(KeysArray.Key);
		if (!Curve)
		{
			continue;
		}
		Curve->Modify();
		
		const TConstArrayView<FKeyHandle>& AllKeyHandles = KeysArray.Value.AllKeyHandles;
		const TConstArrayView<FVector2d>& AllKeyPositions = KeysArray.Value.AllKeyPositions;
		for (const FContiguousKeyMapping::FContiguousKeys& Keys : KeysArray.Value.KeysArray)
		{
			const TConstArrayView<int32>& Indices = Keys.Indices;
				
			// Get the key before & after the blended keys
			const int32 BeforeIndex = Keys.PreviousIndex != INDEX_NONE ? Keys.PreviousIndex : Keys.Indices[0];
			const FVector2d& BeforeBlendRange = AllKeyPositions[BeforeIndex];
			const int32 AfterIndex = Keys.NextIndex != INDEX_NONE ? Keys.NextIndex : Indices[Indices.Num() - 1];
			const FVector2d& AfterBlendRange = AllKeyPositions[AfterIndex];

			const int32 NumIndices = Indices.Num();
			KeyHandles.SetNum(NumIndices);
			KeyPositions.SetNum(NumIndices);

			// Move through every blended key and blend it
			TweeningUtils::FKeyBlendInfo::ForEachKey(InBlendValue, BeforeBlendRange, AfterBlendRange, AllKeyPositions, Indices,
				[&InDoBlend, &KeyPositions, &KeyHandles, &AllKeyHandles, &Indices](int32 Index, const TweeningUtils::FKeyBlendInfo& BlendInfo)
				{
					const double NewValue = InDoBlend(BlendInfo);
					KeyPositions[Index] = FKeyPosition(BlendInfo.Current.X, NewValue);
					KeyHandles[Index] = AllKeyHandles[Indices[Index]];
				});
				
			Curve->SetKeyPositions(KeyHandles, KeyPositions);
			bDidBlend = true;
		}
	}

	return bDidBlend;
}
}
