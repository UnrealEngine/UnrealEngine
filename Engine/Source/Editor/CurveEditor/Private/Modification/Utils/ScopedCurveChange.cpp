// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modification/Utils/ScopedCurveChange.h"

#include "CurveEditor.h"
#include "CurveModel.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "Modification/Keys/Data/GenericCurveChangeData.h"
#include "Modification/Keys/GenericCurveChangeCommand.h"
#include "Modification/Keys/GenericCurveChangeUtils.h"
#include "Modification/Keys/SnapshotPerfDebugUtils.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "SCurveEditor.h"

namespace UE::CurveEditor
{
static TAutoConsoleVariable<bool> CVarLogUndoKeyChangeSize(
	TEXT("CurveEditor.LogDiffPerfStats"),
	false,
	TEXT("Whenever a key change is made, whether to log debug info (time spent diffing, bytes used for the diff, the final bytes on undo stack size).")
	);

FScopedCurveChange::FScopedCurveChange(
	TWeakPtr<FCurveEditor> InCurveEditor, FCurveChangeDiff InKeyChangeDiff, const FText& InDescription, EScopedKeyChangeFlags InFlags
	)
	: FScopedChangeBase(MoveTemp(InCurveEditor), InDescription.IsEmpty() ? NSLOCTEXT("CurveEditor", "ChangeKeys", "Change Keys") : InDescription)
	, ChangeDiff(MoveTemp(InKeyChangeDiff))
	, Flags(InFlags)
{}

FScopedCurveChange::FScopedCurveChange(
	FCurvesSnapshotBuilder InDataToDiff, const FText& InDescription, EScopedKeyChangeFlags InFlags
	)
	: FScopedCurveChange(
		InDataToDiff.WeakCurveEditor,
		FCurveChangeDiff(InDataToDiff.WeakCurveEditor, MoveTemp(InDataToDiff.Snapshot), InDataToDiff.CapturedDataFlags),
		InDescription, InFlags
		)
{}

FScopedCurveChange::~FScopedCurveChange()
{
	const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin();
	if (!CurveEditorPin)
	{
		return;
	}

	// Early out without expensive call to ComputeDiff.
	const bool bRevertOnCancelled = EnumHasAnyFlags(Flags, EScopedKeyChangeFlags::RevertOnCancel);
	const bool bHasBeenCancelled = IsCancelled();
	if (bHasBeenCancelled && !bRevertOnCancelled)
	{
		return;
	}

	FAutoScopedDurationTimer TimeMeasurement;
	FGenericCurveChangeData DeltaChange = ChangeDiff.ComputeDiff();
	const auto LogPerfData = [this, &TimeMeasurement, &DeltaChange]
	{
		UE_CLOG(CVarLogUndoKeyChangeSize.GetValueOnAnyThread(), LogCurveEditor, Log, TEXT("Change'%s' --- Undo size: %s ---\t Diff: Time %f ms, %s"),
			GUndo ? *GUndo->GetContext().Title.ToString() : *Description.ToString(),
			*FText::AsMemory(DeltaChange.GetAllocatedSize()).ToString(),
			FTimespan::FromSeconds(TimeMeasurement.GetTime()).GetTotalMilliseconds(),
			*DumpSnapshotPerfData(ChangeDiff.GetSnapshot(), ECurvesSnapshotPerfFlags::All)
			); 
	};
	
	if (!DeltaChange)
	{
		return;
	}
	
	if (!bHasBeenCancelled)
	{
		LogPerfData(); // Important to do this before MoveTemp
		TryAppendCommand(MakeUnique<FGenericCurveChangeCommand>(MoveTemp(DeltaChange)));
	}
	else
	{
		LogPerfData();
		GenericCurveChange::RevertChange(*CurveEditorPin, DeltaChange);
	}
}
}
