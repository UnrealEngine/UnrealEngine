// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/KeyInCurveId.h"

#include "CurveEditor.h"
#include "Containers/Map.h"

namespace UE::CurveEditorTools
{
void ModifyCurves(TConstArrayView<FKeyInCurveId> InKeysToMirror, const FCurveEditor& InCurveEditor)
{
	// There's no harm calling Modify multiple times, but it's a waste of operations.
	// Array instead of set because there will be a relatively low number of curves (<1000).
	TArray<FCurveModelID> ModifiedCurves; 
	for (const FKeyInCurveId& KeyInCurveId : InKeysToMirror)
	{
		const FCurveModelID CurveId = KeyInCurveId.CurveId;
		FCurveModel* Model = InCurveEditor.FindCurve(CurveId);
		if (Model && !ModifiedCurves.Contains(CurveId))
		{
			ModifiedCurves.AddUnique(CurveId);
			Model->Modify();
		}
	}
}
	
TMap<FCurveModelID, TArray<FKeyHandle>> SplitKeysInCurves(TConstArrayView<FKeyInCurveId> InKeys)
{
	TMap<FCurveModelID, TArray<FKeyHandle>> Result;
	for (const FKeyInCurveId& KeyInCurveId : InKeys)
	{
		Result.FindOrAdd(KeyInCurveId.CurveId).Add(KeyInCurveId.KeyId);
	}
	return Result;
}
}
