// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LatticeDragOp.h"
#include "Modification/Utils/ScopedCurveChange.h"
#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "Tools/Lattice/Mirror/LatticeTangentsPivotOp.h"

namespace UE::CurveEditorTools
{
/**
 * Data used while a control point, edge, or cell is dragged: after FDelayedDragData has detected a pointer drag, or between
 * ICurveEditorLatticeTool::BeginDragControlPoint and EndDragControlPoint.
 */
struct FDragOpData
{
	/** Handles drags that started on a control point. */
	TUniquePtr<FLatticeDragOp> DragOp;
	/** This transaction is active for the duration of the drag. */
	TUniquePtr<FScopedTransaction> Transaction;
	/** Transactions the key changes */
	TUniquePtr<CurveEditor::FScopedCurveChange> KeyChange;
		
	/** Adjusts tangents while dragging a control point or edge. */
	TMap<FCurveModelID, FLatticeTangentsPivotOp> TangentPivotOps;

	/** False until the first drag actually changes keys. We only need to capture undo state just before the first change. */
	bool bSavedUndoState = false;

	explicit FDragOpData(TWeakPtr<FCurveEditor> InCurveEditor, TUniquePtr<FLatticeDragOp> DragOp, const FText& TransactionText)
		: DragOp(MoveTemp(DragOp))
		, Transaction(MakeUnique<FScopedTransaction>(TEXT("CurveEditorLatticeTool"), TransactionText, nullptr))
		, KeyChange([InCurveEditor]
		{
			using namespace UE::CurveEditor;
			return MakeUnique<FScopedCurveChange>(
				FCurvesSnapshotBuilder(
					InCurveEditor,
					ECurveChangeFlags::MoveKeysAndRemoveStackedKeys | ECurveChangeFlags::KeyAttributes
					).TrackSelectedCurves()
				);
		}())
	{}
};
}
