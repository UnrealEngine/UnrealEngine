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
#include "Modification/Keys/Diff/MultiGenericCommandAppender.h"
#include "UObject/Object.h"

namespace UE::CurveEditor
{
static TAutoConsoleVariable<bool> CVarLogUndoKeyChangeSize(
	TEXT("CurveEditor.LogDiffPerfStats"),
	false,
	TEXT("Whenever a key change is made, whether to log debug info (time spent diffing, bytes used for the diff, the final bytes on undo stack size).")
	);

static TAutoConsoleVariable<bool> CVarUseNewUndoSystem(
	TEXT("CurveEditor.UseNewUndoSystem"), true, TEXT("Whether to use the new undo system. Warning: There may still be some bugs.")
	);

static void ModifyCurves(const TSharedPtr<FCurveEditor>& InCurveEditorPin, const FCurveChangeDiff& InChangeDiff)
{
	for (const TPair<FCurveModelID, FCurveDiffingData>& Pair : InChangeDiff.GetSnapshot().CurveData)
	{
		if (FCurveModel* CurveModel = InCurveEditorPin->FindCurve(Pair.Key))
		{
			CurveModel->Modify();
		}
	}
}

FScopedCurveChange::FScopedCurveChange(
	TWeakPtr<FCurveEditor> InCurveEditor, FCurveChangeDiff InKeyChangeDiff, const FText& InDescription, EScopedKeyChangeFlags InFlags
	)
	: FScopedChangeBase(MoveTemp(InCurveEditor), InDescription.IsEmpty() ? NSLOCTEXT("CurveEditor", "ChangeKeys", "Change Keys") : InDescription)
	, Transaction(Description)
	, ChangeDiff(MoveTemp(InKeyChangeDiff))
	, Flags(InFlags)
{
	const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin();
	if (CurveEditorPin && !CVarUseNewUndoSystem.GetValueOnAnyThread())
	{
		// If the new undo system is disabled, just do what we did before: call Modify().
		ModifyCurves(CurveEditorPin, ChangeDiff);
	}
}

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
	if (!CVarUseNewUndoSystem.GetValueOnAnyThread())
	{
		return;
	}
	
	const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin();
	if (!CurveEditorPin)
	{
		return;
	}

	const bool bRevertOnCancelled = EnumHasAnyFlags(Flags, EScopedKeyChangeFlags::RevertOnCancel);
	const bool bHasBeenCancelled = IsCancelled();
	if (bHasBeenCancelled)
	{
		Transaction.Cancel();
	}
	// Early out without expensive call to ComputeDiff.
	if (bHasBeenCancelled && !bRevertOnCancelled)
	{
		return;
	}

	FAutoScopedDurationTimer TimeMeasurement;
	const auto LogPerfData = [this, &TimeMeasurement](SIZE_T InAllocationSize)
	{
		UE_CLOG(CVarLogUndoKeyChangeSize.GetValueOnAnyThread(), LogCurveEditor, Log, TEXT("Change'%s' --- Undo size: %s ---\t Diff: Time %f ms, %s"),
			GUndo ? *GUndo->GetContext().Title.ToString() : *Description.ToString(),
			*FText::AsMemory(InAllocationSize).ToString(),
			FTimespan::FromSeconds(TimeMeasurement.GetTime()).GetTotalMilliseconds(),
			*DumpSnapshotPerfData(ChangeDiff.GetSnapshot(), ECurvesSnapshotPerfFlags::All)
			); 
	};
	
	if (!bHasBeenCancelled)
	{
		// The ProcessDiffs will call FTransactionManager::AppendChange repeatedly - once for each curve changed.
		// As each call starts a FScopedTransaction, we should group them all under one transaction in case whatever code uses FScopedCurveChange
		// has not started an outer FScopedTransaction of their own.
		const FScopedTransaction GroupTransactions(Description);
		
		FMultiGenericCommandAppender CommandAppender(CurveEditorPin);
		ChangeDiff.ProcessDiffs(CommandAppender);
		LogPerfData(CommandAppender.GetAllocationSize()); 
	}
	else
	{
		FGenericCurveChangeData DeltaChange = ChangeDiff.ComputeDiff();
		GenericCurveChange::RevertChange(*CurveEditorPin, DeltaChange);
		LogPerfData(DeltaChange.GetAllocatedSize()); 
	}
}
}
