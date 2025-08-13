// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modification/Utils/ScopedSelectionChange.h"

#include "CurveEditor.h"
#include "Internationalization/Internationalization.h"
#include "Modification/Selection/SelectionChangeCommand.h"
#include "Modification/Selection/SelectionChangeUtils.h"

#define LOCTEXT_NAMESPACE "FScopedSelectionChange"

namespace UE::CurveEditor
{
FScopedSelectionChange::FScopedSelectionChange(TWeakPtr<FCurveEditor> InCurveEditor, EScopedSelectionChangeFlags InFlags)
	: FScopedSelectionChange(MoveTemp(InCurveEditor), LOCTEXT("ChangeSelection", "Change selection"), InFlags)
{}

FScopedSelectionChange::FScopedSelectionChange(TWeakPtr<FCurveEditor> InCurveEditor, const FText& InDescription, EScopedSelectionChangeFlags InFlags)
	: FScopedChangeBase(MoveTemp(InCurveEditor), InDescription)
	, Flags(InFlags)
{
	if (const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin())
	{
		OriginalSelection = CurveEditorPin->Selection;
	}
}

FScopedSelectionChange::~FScopedSelectionChange()
{
	const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin();
	if (IsCancelled() || !CurveEditorPin)
	{
		return;
	}

	// Early out without expensive call to DiffSelection.
	const bool bRevertOnCancelled = EnumHasAnyFlags(Flags, EScopedSelectionChangeFlags::RevertOnCancel);
	const bool bHasBeenCancelled = IsCancelled();
	if (bHasBeenCancelled && !bRevertOnCancelled)
	{
		return;
	}

	FSelectionDeltaChange DeltaChange = DiffSelection(OriginalSelection, CurveEditorPin->Selection);
	if (!DeltaChange)
	{
		return;
	}
	
	if (!bHasBeenCancelled)
	{
		TryAppendCommand(MakeUnique<FSelectionChangeCommand>(CurveEditorPin, MoveTemp(DeltaChange)));
	}
	else
	{
		RevertSelectionChange(CurveEditorPin->Selection, DeltaChange);
	}
}
}

#undef LOCTEXT_NAMESPACE