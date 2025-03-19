// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Drag/LatticeDragOp.h"
#include "Framework/DelayedDrag.h"
#include "ICurveEditorToolExtension.h"
#include "LatticeControlsDrawData.h"
#include "LatticeDeformer2D.h"
#include "Mirror/LatticeEdgeTangentMirrorOp.h"
#include "Mirror/LatticePointTangentMirrorOp.h"
#include "Misc/CurveChangeListener.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/LatticeDrawUtils.h"
#include "ScopedTransaction.h"
#include "Templates/SharedPointer.h"
#include "UObject/UnrealType.h"

class FCurveEditor;
class FText;
class UCurveEditorTools_LatticeUndoData;
struct FTransactionContext;
enum class ETransactionStateEventType : uint8;

namespace UE::CurveEditorTools
{
struct FLatticeBounds;

enum class ELatticeUpdateFlags : uint8
{
	None,
	/** Don't generate any transaction for this update. */
	NoTransaction = 1 << 1
};
ENUM_CLASS_FLAGS(ELatticeUpdateFlags);
	
/**
 * Places a simple lattice deformer over the selection.
 * The grid is a simple rectangle. You can reshape by moving the points or edges of the rectangle.
 */
class FCurveEditorLatticeTool : public ICurveEditorToolExtension, public FGCObject
{
public:
	
	explicit FCurveEditorLatticeTool(TWeakPtr<FCurveEditor> InCurveEditor);
	virtual ~FCurveEditorLatticeTool() override;

	//~ Begin ICurveEditorToolExtension Interface
	virtual void Tick(const FGeometry& InViewContainerGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual void OnPaint(const FPaintArgs& InPaintArgs, const FGeometry& InViewContainerGeometry, const FSlateRect& InMyCullingRect, FSlateWindowElementList& OutDrawElements, int32 InPaintOnLayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDoubleClick(TSharedRef<SWidget> OwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonDown(TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnFinishedPointerInput() override;
	virtual void OnToolActivated() override;
	virtual void OnToolDeactivated() override;
	virtual void BindCommands(TSharedRef<FUICommandList> CommandBindings) override;
	virtual FText GetLabel() const override;
	virtual FText GetDescription() const override;
	virtual FSlateIcon GetIcon() const override;
	//~ End ICurveEditorToolExtension Interface

	//~ Begin FGCObject Interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override {  return FString("FCurveEditorLatticeTool"); }
	//~ End FGCObject Interface

private:
	
	/** Weak pointer back to the owning curve editor. */
	TWeakPtr<FCurveEditor> WeakCurveEditor;

	/** Holds any data that exists only when the deformer exists. The deformer exists the selection consists of least 2 keys at different locations. */
	struct FLatticeDeformerState
	{
		/** Does the actual deforming calculations of the points. */
		FLatticeDeformer2D Deformer;

		/**
		 * Tells us when a curve is externally modified, so we can update the bounds.
		 * Listens for changes on individual curves and cleans up the subscriptions on destruction.
		 */
		FCurveChangeListener CurveChangeListener;
		
		/** Guard to not recompute bounds when FCurveModel::OnCurveModified broadcasts due to a change we have initiated. */
		bool bIsModifyingCurves = false;
		/** If true, the curves have been modified and the lattice overlay should be recomputed next frame. */
		bool bHasRequestedRefresh = false;
		/** The flags to use when bHasRequestedRefresh == true. */
		ELatticeUpdateFlags RefreshFlags = ELatticeUpdateFlags::None;

		explicit FLatticeDeformerState(const FLatticeBounds& Lattice, const TSharedRef<FCurveEditor>& InCurveEditor);
	};
	/** Set when there is a valid selection in view. */
	TOptional<FLatticeDeformerState> LatticeDeformerState;
	/** The selection serial number when the deformer was initialized. */
	uint32 SelectionSerialNumber = 0;
	
	/** How to draw LatticeDeformer. Set only when the selection, over which the controls are drawn, is visible.*/
	TOptional<FLatticeControlsDrawData> DrawData;

	/** The last mouse position received by OnMouseMove. */
	FVector2D FinalMouseScreenSpacePosition;

	struct FDragOpData
	{
		/** Handles drags that started on a control point. */
		TUniquePtr<FLatticeDragOp> DragOp;
		FScopedTransaction Transaction;

		FDragOpData(TUniquePtr<FLatticeDragOp> DragOp, const FText& TransactionText)
			: DragOp(MoveTemp(DragOp))
			, Transaction(TEXT("CurveEditorLatticeTool"), TransactionText, nullptr)
		{}
	};
	
	struct FDelayedDragData
	{
		/** Set when attempting to move a drag handle. This allows us to tell the difference between a click and a click-drag. */
		FDelayedDrag DelayedDrag;

		/** Bounds when the op was started. */
		const FLatticeBounds Bounds;
		/** Hover state when the op was started. */
		const FLatticeHoverState HoverState;

		/** Set if the drag up was started. */
		TOptional<FDragOpData> ActiveOperation;
		/** Adjust tangents while dragging on an edge.*/
		TOptional<FLatticeEdgeTangentsMirrorOp> EdgeDragTangentMirrorOperation;
		/** Adjusts tangents while dragging on a control point. */
		TOptional<FLatticePointTangentsMirrorOp> PointDragTangentMirrorOperation;
		
		explicit FDelayedDragData(
			const FVector2D& InInitialPosition, const FKey& InEffectiveKey, const FLatticeBounds& InBounds, const FLatticeHoverState& InHoverState
			)
			: DelayedDrag(InInitialPosition, InEffectiveKey), Bounds(InBounds), HoverState(InHoverState)
		{}
	};
	TOptional<FDelayedDragData> DelayedDragData;

	/**
	 * We store the shape of the lattice grid before starting the drag operation.
	 * This way, we can restore the shape of the grid when the user undo-es.
	 */
	TObjectPtr<UCurveEditorTools_LatticeUndoData> UndoObject;
	
	/** Creates or destroys LatticeDeformer based on the selection. */
	void UpdateDeformerBounds(const TSharedRef<FCurveEditor>& InCurveEditor, ELatticeUpdateFlags InRefreshFlags = ELatticeUpdateFlags::None);

	/** Updates the bounds after the user has externally moved the keys, e.g. MMB move keys, etc. */
	void OnCurvesModified();
	/**  */
	void OnTransactionStateChanged(const FTransactionContext& TransactionContext, ETransactionStateEventType TransactionStateEvent);
	
	/** Call this if the keys have externally moved. Tries to fit the lattice grid over the keys or reconstructs a new rectangular one if not possible. */
	void RecomputeLatticeGrid(const TSharedRef<FCurveEditor>& InCurveEditor, ELatticeUpdateFlags InRefreshFlags = ELatticeUpdateFlags::None);
	void RecomputeLatticeGrid(ELatticeUpdateFlags InRefreshFlags = ELatticeUpdateFlags::None);
	
	/** Stops the active drag operation. */
	void CancelDrag();

	/** Recomputes all draw data. */
	void RecomputeDrawData(const FGeometry& InViewContainerGeometry, const TSharedPtr<FCurveEditor>& InCurveEditor);
	/** Populates the control points and edges. */
	TArray<FVector2D> ComputeDrawControlPoints(const FCurveEditor& InCurveEditor) const;
	TArray<FLatticeControlEdge> ComputeDrawControlEdges(TConstArrayView<FVector2D> InControlPoints) const;

	/** Starts a new drag drop operation based on whether a control point, edge, or cell is hovered. */
	void StartDragDrop(const FLatticeBounds& InBounds, const FLatticeHoverState& InHoverState);
	/** Called when a control point is dragged. */
	void OnMoveControlPoint(TConstArrayView<int32> InVertexIndices, TConstArrayView<FVector2D> InNewControlPointPositions, EPropertyChangeType::Type InChangeType);
	/** Called when an edge is dragged. */
	void OnMoveEdge(TConstArrayView<int32> InVertexIndices, TConstArrayView<FVector2D> InNewControlPointPositions, EPropertyChangeType::Type InChangeType);
	/** Generic function for updating control points. */
	void OnSetControlPoints(TConstArrayView<int32> InControlPointsToUpdate, TConstArrayView<FVector2D> InNewControlPoints, EPropertyChangeType::Type InChangeType);

	/** Moves the clicked edge to the opposite edge, effectively flattening the curve sections. */
	void MoveEdgeToOpposite(int32 InEdgeIndex);
	/** Mirrors all points in the grid across an imaginary, x-axis aligned edge going through the grid center. Only if the grid consists of a single cell. */
	void MirrorGrid();
	
	const FLatticeDeformer2D& GetDeformer() const { check(LatticeDeformerState); return LatticeDeformerState->Deformer; }
	FLatticeDeformer2D& GetDeformer() { check(LatticeDeformerState); return LatticeDeformerState->Deformer; }

	/**
	 * Invokes InCallback if there is a lattice grid shown and the user left clicks somewhere.
	 * @return False if InCallback was not invoked. Otherwise, whatever InCallback returned. */
	template<typename TCallback> requires std::is_invocable_r_v<bool, TCallback, const FLatticeHoverState&, const FLatticeBounds&>
	bool ComputeHoverStateForLeftClick(const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent, TCallback&& InCallback);

	/** Shared logic for unregistering global transaction delegate. */
	void UnregisterTransactionStateChanged() const;
};

inline void FCurveEditorLatticeTool::RecomputeLatticeGrid(ELatticeUpdateFlags InRefreshFlags)
{
	if (const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin())
	{
		RecomputeLatticeGrid(CurveEditorPin.ToSharedRef(), InRefreshFlags);
	}
}
}
