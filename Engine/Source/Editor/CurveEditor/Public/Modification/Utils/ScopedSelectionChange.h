// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveEditorSelection.h"
#include "ScopedChangeBase.h"

#define UE_API CURVEEDITOR_API

namespace UE::CurveEditor
{
/**
 * Saves the current selection state and on destruction compares it against the then current selection. If the selection has changed, it appends
 * an undo-able action to the curve editor transaction manager.
 *
 * You can safely use this within the scope of a FScopedTransaction. In that case, the command will be added as sub-transaction to the parent
 * transaction.
 */
class FScopedSelectionChange : public FScopedChangeBase
{
public:

	[[nodiscard]] UE_API explicit FScopedSelectionChange(TWeakPtr<FCurveEditor> InCurveEditor);
	[[nodiscard]] UE_API explicit FScopedSelectionChange(TWeakPtr<FCurveEditor> InCurveEditor, const FText& InDescription);
	
	UE_API ~FScopedSelectionChange();

private:

	/** The selection the editor had when the transaction was started.  */
	FCurveEditorSelection OriginalSelection;
};
}

#undef UE_API
