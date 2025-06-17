// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modification/Utils/ScopedSelectionChange.h"

#include "CurveEditor.h"
#include "Internationalization/Internationalization.h"
#include "Modification/Selection/SelectionChangeCommand.h"
#include "Modification/Selection/SelectionChangeUtils.h"

#define LOCTEXT_NAMESPACE "FScopedSelectionChange"

namespace UE::CurveEditor
{
FScopedSelectionChange::FScopedSelectionChange(TWeakPtr<FCurveEditor> InCurveEditor)
	: FScopedSelectionChange(MoveTemp(InCurveEditor), LOCTEXT("ChangeSelection", "Change selection"))
{}

FScopedSelectionChange::FScopedSelectionChange(TWeakPtr<FCurveEditor> InCurveEditor, const FText& InDescription)
	: FScopedChangeBase(MoveTemp(InCurveEditor), InDescription)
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
	
	if (FSelectionDeltaChange DeltaChange = DiffSelection(OriginalSelection, CurveEditorPin->Selection))
	{
		TryAppendCommand(MakeUnique<FSelectionChangeCommand>(MoveTemp(DeltaChange)));
	}
}
}

#undef LOCTEXT_NAMESPACE