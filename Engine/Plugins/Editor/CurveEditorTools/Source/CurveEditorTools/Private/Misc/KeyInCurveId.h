// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Curves/KeyHandle.h"
#include "CurveEditorTypes.h"
#include "Serialization/Archive.h"

class FCurveEditor;

namespace UE::CurveEditorTools
{
/** Identifies a key on a curve. */
struct FKeyInCurveId
{
	FKeyHandle KeyId;
	FCurveModelID CurveId;

	friend FArchive& operator<<(FArchive& InArchive, FKeyInCurveId& InCurveData)
	{
		InArchive << InCurveData.KeyId;
		InArchive << InCurveData.CurveId;
		return InArchive;
	}
};

/** Calls Modify on the referenced curves. */
void ModifyCurves(TConstArrayView<FKeyInCurveId> InKeysToMirror, const FCurveEditor& InCurveEditor);
	
/** Flattens the array a mapping of curve ids to the handles that belong to themm */
TMap<FCurveModelID, TArray<FKeyHandle>> SplitKeysInCurves(TConstArrayView<FKeyInCurveId> InKeys);
}
