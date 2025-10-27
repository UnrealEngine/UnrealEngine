// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericCurveChangeCommand.h"

#include "Algo/AllOf.h"
#include "CurveEditor.h"
#include "HAL/IConsoleManager.h"
#include "Modification/Keys/GenericCurveChangeUtils.h"
#include "SCurveEditor.h"

namespace UE::CurveEditor
{
namespace Private
{
static TAutoConsoleVariable<bool> CVarValidateCurveExistenceOnUndoRedo(
	TEXT("CurveEditor.ValidateCurveExistenceOnUndoRedo"),
	true,
	TEXT("Validates that the curves referenced by undo / redo commands exist and logs a failing ensure if not. This helps find bugs with undo / redo.")
	);

template<typename TValue>
static bool AllCurvesExist(const TMap<FCurveModelID, TUniquePtr<FCurveModel>>& InCurves, const TMap<FCurveModelID, TValue>& InDataMap)
{
	return Algo::AllOf(InDataMap, [&InCurves](const TPair<FCurveModelID, TValue>& Pair)
	{
		return InCurves.Contains(Pair.Key);
	});
}

static void ValidateCurveExistence(const TMap<FCurveModelID, TUniquePtr<FCurveModel>>& InCurves, const FGenericCurveChangeData& InDeltaChange)
{
	if (!CVarValidateCurveExistenceOnUndoRedo.GetValueOnAnyThread())
	{
		return;
	}

	const bool bAllExist = AllCurvesExist(InCurves, InDeltaChange.MoveKeysData.ChangedCurves)
		&& AllCurvesExist(InCurves, InDeltaChange.AddKeysData.SavedCurveState)
		&& AllCurvesExist(InCurves, InDeltaChange.RemoveKeysData.SavedCurveState)
		&& AllCurvesExist(InCurves, InDeltaChange.KeyAttributeData.ChangedCurves)
		&& AllCurvesExist(InCurves, InDeltaChange.CurveAttributeData.ChangeData);

	// Hitting this means that the transaction contains data for FCurveModel that no longer is in the FCurveEditor. See CL description.
	ensureMsgf(bAllExist, TEXT("The curve change references some curves that do not exist in FCurveEditor. Investigate."));
	UE_CLOG(!bAllExist, LogCurveEditor, Warning, TEXT("The curve change references some curves that do not exist in FCurveEditor. Investigate."));
}
}
	
void FGenericCurveChangeCommand::Apply(UObject* Object)
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor())
	{
		Private::ValidateCurveExistence(CurveEditor->GetCurves(), DeltaChange);
		GenericCurveChange::ApplyChange(CurveEditor->GetCurves(), DeltaChange);
	}
}

void FGenericCurveChangeCommand::Revert(UObject* Object)
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditor())
	{
		Private::ValidateCurveExistence(CurveEditor->GetCurves(), DeltaChange);
		GenericCurveChange::RevertChange(CurveEditor->GetCurves(), DeltaChange);
	}
}

SIZE_T FGenericCurveChangeCommand::GetSize() const
{
	return DeltaChange.GetAllocatedSize() + sizeof(FGenericCurveChangeCommand);
}

FString FGenericCurveChangeCommand::ToString() const
{
	return TEXT("FGenericCurveChangeCommand");
}
}
