// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveEditorSelection.h"
#include "Misc/EnumClassFlags.h"
#include "ScopedChangeBase.h"

#define UE_API CURVEEDITOR_API

namespace UE::CurveEditor
{
enum class EScopedSelectionChangeFlags : uint8
{
	None,

	/** Revert the change if FScopedSelectionChange or surrounding FScopedTransaction becomes cancelled. */
	RevertOnCancel = 1 << 0,

	Default = RevertOnCancel
};
ENUM_CLASS_FLAGS(EScopedSelectionChangeFlags);
	
/**
 * Saves the current selection state and on destruction compares it against the then current selection. If the selection has changed, it appends
 * an undo-able action to the curve editor transaction manager.
 *
 * You can safely use this within the scope of a FScopedTransaction. In that case, the command will be added as sub-transaction to the parent
 * transaction.
 *
* The following is operations are supported:
 * - Combination with FScopedKeyChange (@see FScopedKeyChange for detailed explanation).
 * - Nesting within FScopedTransaction; if the outer FScopedTransaction is cancelled, FScopedSelectionChange can detect this (@see EScopedSelectionChangeFlags).
 * - Nested FScopedSelectionChange
 */
class FScopedSelectionChange : public FScopedChangeBase
{
public:

	[[nodiscard]] UE_API explicit FScopedSelectionChange(
		TWeakPtr<FCurveEditor> InCurveEditor, EScopedSelectionChangeFlags InFlags = EScopedSelectionChangeFlags::Default
		);
	[[nodiscard]] UE_API explicit FScopedSelectionChange(
		TWeakPtr<FCurveEditor> InCurveEditor, const FText& InDescription,
		EScopedSelectionChangeFlags = EScopedSelectionChangeFlags::Default
		);
	
	UE_API ~FScopedSelectionChange();

private:

	/** Flags that affect the behaviour of this change. */
	const EScopedSelectionChangeFlags Flags;
	
	/** The selection the editor had when the transaction was started.  */
	FCurveEditorSelection OriginalSelection;
};
}

#undef UE_API
