// Copyright Epic Games, Inc. All Rights Reserved.

#include "CurveEditorLatticeTool.h"

#include "CurveEditor.h"
#include "CurveEditorToolCommands.h"
#include "CoreGlobals.h"
#include "Drag/LatticeDragOp_MoveControlPoints.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Internationalization/Text.h"
#include "Mirror/LatticeEdgeTangentMirrorOp.h"
#include "Mirror/LatticePointTangentMirrorOp.h"
#include "Misc/CurvePointSnapper.h"
#include "Misc/LatticeDrawUtils.h"
#include "Misc/LatticeUtils.h"
#include "Misc/VectorMathUtils.h"
#include "Misc/Mirror/MirrorUtils.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/LatticeUndoData.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "FCurveEditorLatticeTool"

namespace UE::CurveEditorTools
{
FCurveEditorLatticeTool::FCurveEditorLatticeTool(TWeakPtr<FCurveEditor> InCurveEditor)
	: WeakCurveEditor(InCurveEditor)
	, FinalMouseScreenSpacePosition()
	, UndoObject(
		NewObject<UCurveEditorTools_LatticeUndoData>(GetTransientPackage(), UCurveEditorTools_LatticeUndoData::StaticClass(), NAME_None, RF_Transactional)
	)
{
	UndoObject->OnPostEditUndo.AddLambda([this, CurveEditor = InCurveEditor]
	{
		const TSharedPtr<FCurveEditor> Editor = CurveEditor.Pin();
		if (!Editor)
		{
			return;
		}

		// LatticeDeformerState is unset if the user redo-es the first transaction which set the initial selection...
		if (LatticeDeformerState)
		{
			UndoObject->RestoreDeformerState(GetDeformer());
			
			UndoObject->RestoreEditorState(*Editor);
			// We need to overwrite our serial number of next frame UpdateDeformerBounds will think that the selection has changed and reinit.
			SelectionSerialNumber = UndoObject->GetSelectionSerialNumber();

			// If user undo-es the first transaction, next tick we'll notice that nothing is selected and destroy the deformer.
		}
		else
		{
			// ... in that case, we refresh the selection and next tick, we'll compute the bounds, which will end up have the rectangular starting shape.
			UndoObject->RestoreEditorState(*Editor);
		}
	});
}

FCurveEditorLatticeTool::~FCurveEditorLatticeTool()
{
	UnregisterTransactionStateChanged();
}

void FCurveEditorLatticeTool::Tick(const FGeometry& InViewContainerGeometry, const double InCurrentTime, const float InDeltaTime)
{
	// DrawData needs to be updated in Tick. InViewContainerGeometry is slightly smaller in OnPaint than in OnTick/OnMouseButtonDown, etc.
	// This results in the hover state not being displayed correctly. For that reason, we generate the data in OnTick and draw it in OnPaint.
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	if (!CurveEditor)
	{
		return;
	}
	
	if (LatticeDeformerState && LatticeDeformerState->bHasRequestedRefresh)
	{
		const ELatticeUpdateFlags Flags = LatticeDeformerState->RefreshFlags;
		LatticeDeformerState->RefreshFlags = ELatticeUpdateFlags::None;
		LatticeDeformerState->bHasRequestedRefresh = false;
		RecomputeLatticeGrid(CurveEditor.ToSharedRef(), Flags);
	}
	else
	{
		UpdateDeformerBounds(CurveEditor.ToSharedRef());
	}
		
	if (LatticeDeformerState.IsSet())
	{
		DrawData.Emplace();
		RecomputeDrawData(InViewContainerGeometry, CurveEditor);
	}
	else
	{
		DrawData.Reset();
	}
}

void FCurveEditorLatticeTool::OnPaint(
	const FPaintArgs& InPaintArgs,
	const FGeometry& InViewContainerGeometry,
	const FSlateRect& InMyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 InPaintOnLayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled
	) const
{
	if (DrawData.IsSet())
	{
		DrawLatticeControls(*DrawData, InViewContainerGeometry, OutDrawElements, InPaintOnLayerId);
	}
}

FReply FCurveEditorLatticeTool::OnMouseButtonDoubleClick(
	TSharedRef<SWidget> OwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent
	)
{
	CancelDrag();
	const bool bHandled = ComputeHoverStateForLeftClick(InViewContainerGeometry, InMouseEvent,
		[this](const FLatticeHoverState& HoverState, const FLatticeBounds&)
		{
			// Double clicking the center will mirror everything with the midpoint being a horizontal line through center of the grid.
			if (HoverState.HoveredCell)
			{
				const FScopedTransaction Transaction(LOCTEXT("FlipCurves", "Flip curves"));
				MirrorGrid();
				return true;
			}
			if (HoverState.HoveredEdge)
			{
				const FScopedTransaction Transaction(LOCTEXT("FlattenCurves", "Flatten curves"));
				MoveEdgeToOpposite(*HoverState.HoveredEdge);
				return true;
			}
			return false;
		});
	return bHandled
		// Capturing the mouse is important so OnMouseButtonDown and OnMouseButtonUp are called on us instead of bubbling them up the hierarchy.
		// Without this, SInteractiveCurveEditorView::OnMouseButtonUp can cause a curve to be clicked and select all keys under it.
		? FReply::Handled().CaptureMouse(OwningWidget)
		: FReply::Unhandled();
}
	
FReply FCurveEditorLatticeTool::OnMouseButtonDown(
	TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent
	)
{
	CancelDrag();
	const bool bHandled = ComputeHoverStateForLeftClick(InViewContainerGeometry, InMouseEvent,
		[this, &InMouseEvent](const FLatticeHoverState& HoverState, const FLatticeBounds& Bounds)
		{
			if (HoverState.IsHovered())
			{
				DelayedDragData.Emplace(
					InMouseEvent.GetScreenSpacePosition(),
					InMouseEvent.GetEffectingButton(),
					Bounds,
					HoverState
					);
				return true;
			}
			return false;
		});
	
	return bHandled ? FReply::Handled().CaptureMouse(InOwningWidget).PreventThrottling() : FReply::Unhandled();
}

	
FReply FCurveEditorLatticeTool::OnMouseButtonUp(
	TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& MouseEvent
	)
{
	if (DelayedDragData.IsSet())
	{
		FReply Reply = FReply::Handled();
		if (DelayedDragData->DelayedDrag.IsDragging() && ensure(DelayedDragData->ActiveOperation))
		{
			DelayedDragData->ActiveOperation->DragOp->EndDrag(InViewContainerGeometry, MouseEvent);
			// Only return handled if we actually started a drag
			Reply.ReleaseMouseCapture();
		}
		DelayedDragData.Reset();
		return Reply;
	}
	
	return FReply::Unhandled();
}

FReply FCurveEditorLatticeTool::OnMouseMove(
	TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent
	)
{
	FinalMouseScreenSpacePosition = InMouseEvent.GetScreenSpacePosition();
	
	if (DelayedDragData.IsSet())
	{
		FReply Reply = FReply::Handled();

		if (DelayedDragData->DelayedDrag.IsDragging() && ensure(DelayedDragData->ActiveOperation))
		{
			DelayedDragData->ActiveOperation->DragOp->MoveMouse(InViewContainerGeometry, InMouseEvent);
		}
		else if (DelayedDragData->DelayedDrag.AttemptDragStart(InMouseEvent))
		{
			StartDragDrop(DelayedDragData->Bounds, DelayedDragData->HoverState);
			DelayedDragData->ActiveOperation->DragOp->BeginDrag(
				InViewContainerGeometry, InMouseEvent, DelayedDragData->DelayedDrag.GetInitialPosition()
				);
		}
			
		// Steal the capture, as we're now the authoritative widget in charge of a mouse-drag operation
		Reply.CaptureMouse(InOwningWidget);	
		return Reply;
	}
	
	return ICurveEditorToolExtension::OnMouseMove(InOwningWidget, InViewContainerGeometry, InMouseEvent);
}

void FCurveEditorLatticeTool::OnFinishedPointerInput()
{
	if (DelayedDragData && DelayedDragData->ActiveOperation)
	{
		DelayedDragData->ActiveOperation->DragOp->FinishedPointerInput();
	}
}

void FCurveEditorLatticeTool::OnToolActivated()
{
	if (const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin())
	{
		UpdateDeformerBounds(CurveEditor.ToSharedRef());
	}
	
	if (UTransBuffer* Transactor = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr)
	{
		Transactor->OnTransactionStateChanged().AddRaw(this, &FCurveEditorLatticeTool::OnTransactionStateChanged);
	}
}

void FCurveEditorLatticeTool::OnToolDeactivated()
{
	// Clear data. We'll recompute a new grid next time the user activate the tool
	LatticeDeformerState.Reset();
	UnregisterTransactionStateChanged();
}

void FCurveEditorLatticeTool::BindCommands(TSharedRef<FUICommandList> CommandBindings)
{
	TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	if (CurveEditor)
	{
		FIsActionChecked MultiScaleToolIsActive = FIsActionChecked::CreateSP(CurveEditor.ToSharedRef(), &FCurveEditor::IsToolActive, ToolID);
		FExecuteAction ActivateMultiScaleTool = FExecuteAction::CreateSP(CurveEditor.ToSharedRef(), &FCurveEditor::MakeToolActive, ToolID);

		CommandBindings->MapAction(
			FCurveEditorToolCommands::Get().ActivateLatticeTool, ActivateMultiScaleTool, FCanExecuteAction(), MultiScaleToolIsActive
			);
	}
}

FText FCurveEditorLatticeTool::GetLabel() const
{
	return FCurveEditorToolCommands::Get().ActivateLatticeTool->GetLabel();
}

FText FCurveEditorLatticeTool::GetDescription() const
{
	return FCurveEditorToolCommands::Get().ActivateLatticeTool->GetDescription();
}

FSlateIcon FCurveEditorLatticeTool::GetIcon() const
{
	return FCurveEditorToolCommands::Get().ActivateLatticeTool->GetIcon();
}

void FCurveEditorLatticeTool::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(UndoObject);
}

FCurveEditorLatticeTool::FLatticeDeformerState::FLatticeDeformerState(const FLatticeBounds& Lattice, const TSharedRef<FCurveEditor>& InCurveEditor)
	: Deformer(1, 1, Lattice.MinValues, Lattice.MaxValues)
	, CurveChangeListener(InCurveEditor)
{}

void FCurveEditorLatticeTool::UpdateDeformerBounds(const TSharedRef<FCurveEditor>& InCurveEditor, ELatticeUpdateFlags InRefreshFlags)
{
	if (SelectionSerialNumber != InCurveEditor->Selection.GetSerialNumber())
	{
		CancelDrag();
		LatticeDeformerState.Reset();
	}

	if (LatticeDeformerState.IsSet())
	{
		return;
	}

	// Handle the edge case of all points overlapping, or a single key selection.
	// The lattice math does not work when widht or height are 0 due to division by 0; fyi, the deformer handles it with an ensure.
	const FLatticeBounds Bounds = ComputeBounds(*InCurveEditor);
	const FVector2D DeltaValues = Bounds.MaxValues - Bounds.MinValues;
	const bool bTooSmall = DeltaValues.X < UE_KINDA_SMALL_NUMBER || DeltaValues.Y < UE_KINDA_SMALL_NUMBER || InCurveEditor->Selection.Count() <= 1;
	if (Bounds.bIsVisible && !bTooSmall)
	{
		SelectionSerialNumber = InCurveEditor->Selection.GetSerialNumber();
		LatticeDeformerState.Emplace(Bounds, InCurveEditor);
		AddSelectionToDeformer(GetDeformer(), *InCurveEditor);
		LatticeDeformerState->CurveChangeListener.OnCurveModified().AddRaw(this, &FCurveEditorLatticeTool::OnCurvesModified);

		const bool bActuallyTransact = !EnumHasAnyFlags(InRefreshFlags, ELatticeUpdateFlags::NoTransaction)
			// Re-use ongoing transaction if currently recording into buffer
			&& GUndo == nullptr && !GIsTransacting; 
		FScopedTransaction Transaction(TEXT("CurveEditorLatticeTool"), LOCTEXT("SetSelection", "Set lattice selection"), nullptr, bActuallyTransact);
		UndoObject->Modify();
		UndoObject->SaveState(*InCurveEditor, GetDeformer());
	}
}

void FCurveEditorLatticeTool::OnCurvesModified()
{
	// The modification was driven by us?
	if (LatticeDeformerState->bIsModifyingCurves)
	{
		return;
	}

	// If an external change happens during a transaction or undo / redo, and we refresh the grid shape next tick, do not generate another transaction.
	// Instead of next tick, we should defer the change to the end of the current transaction but that is a bit tricky.
	// Instead of implementing the deferring TODO UE-242452: the lattice tool should stop tracking key selection and we should make core Curve Editor track the key selection with transactions. 
	if (GUndo || GIsTransacting)
	{
		LatticeDeformerState->RefreshFlags = ELatticeUpdateFlags::NoTransaction;
	}
	LatticeDeformerState->bHasRequestedRefresh = true;
}

void FCurveEditorLatticeTool::OnTransactionStateChanged(
	const FTransactionContext& Context, ETransactionStateEventType TransactionStateEvent
	)
{
	// Technically, we should check whether the transaction actually affected the lattice... but this isn't computationally expensive so whatever.
	const bool bNeedsRecompute_UndoRedo = TransactionStateEvent == ETransactionStateEventType::UndoRedoFinalized;
	if (bNeedsRecompute_UndoRedo)
	{
		RecomputeLatticeGrid();
	}
}

void FCurveEditorLatticeTool::RecomputeLatticeGrid(const TSharedRef<FCurveEditor>& InCurveEditor, ELatticeUpdateFlags InRefreshFlags)
{
	// This will calculate a new rectangular grid around the points.
	// In the past, we tried to preserve the existing shape by just moving it over the moved keys but there were too many different tools interacting
	// which made this difficult to get right in every case. Hence, we decided just to recompute the grid on move.
	LatticeDeformerState.Reset();
	UpdateDeformerBounds(InCurveEditor, InRefreshFlags);
}

void FCurveEditorLatticeTool::CancelDrag()
{
	if (DelayedDragData && DelayedDragData->ActiveOperation)
	{
		DelayedDragData->ActiveOperation->DragOp->CancelDrag();
	}
	DelayedDragData.Reset();
}
	
void FCurveEditorLatticeTool::RecomputeDrawData(const FGeometry& InViewContainerGeometry, const TSharedPtr<FCurveEditor>& InCurveEditor)
{
	// The widget hierarchy is SCurveEditorViewContainer -> SCurveEditorViewAbsolute.
	// InAllottedGeometry is that of SCurveEditorViewContainer.
	DrawData->MatrixWidth = GetDeformer().NumPointsInWidth();
	DrawData->ControlPoints = ComputeDrawControlPoints(*InCurveEditor);
	const bool bHasControlData = !DrawData->ControlPoints.IsEmpty();
	if (!bHasControlData)
	{
		return;
	}
	
	DrawData->ControlEdges = ComputeDrawControlEdges(DrawData->ControlPoints);
	// No hover highlights while dragging
	if (!DelayedDragData.IsSet())
	{
		DrawData->HoverState = ComputeLatticeHoverState(
			InViewContainerGeometry, FinalMouseScreenSpacePosition,
			DrawData->ControlPoints,DrawData->ControlEdges,
			GetDeformer().NumPointsInWidth(), GetDeformer().NumCells()
		);
	}
}

TArray<FVector2D> FCurveEditorLatticeTool::ComputeDrawControlPoints(const FCurveEditor& InCurveEditor) const
{
	check(LatticeDeformerState);
	TArray<FVector2D> Result;

	const TConstArrayView<FVector2D> ControlPoints = GetDeformer().GetControlPoints();
	Result.SetNumUninitialized(ControlPoints.Num());
	if (!TransformViewToViewContainer(InCurveEditor, ControlPoints, Result))
	{
		return {};
	}
	return Result;
}

TArray<FLatticeControlEdge> FCurveEditorLatticeTool::ComputeDrawControlEdges(TConstArrayView<FVector2D> InControlPoints) const
{
	TArray<FLatticeControlEdge> ControlEdges;
	ControlEdges.SetNumUninitialized(GetDeformer().NumEdges());
	for (int32 EdgeIndex = 0; EdgeIndex < GetDeformer().NumEdges(); ++EdgeIndex)
	{
		const auto[Start, End] = GetDeformer().GetEdgeIndices(EdgeIndex);
		ControlEdges[EdgeIndex] = FLatticeControlEdge(InControlPoints[Start], InControlPoints[End]);
	}
	return ControlEdges;
}

void FCurveEditorLatticeTool::StartDragDrop(const FLatticeBounds& InBounds, const FLatticeHoverState& InHoverState)
{
	const TConstArrayView<FVector2D> ControlPoints = GetDeformer().GetControlPoints();
	if (InHoverState.HoveredControlPoint)
	{
		const int32 ControlPointIndex = *InHoverState.HoveredControlPoint;
		TUniquePtr<FLatticeDragOp> Op = MakeUnique<FLatticeDragOp_MoveControlPoints>(
			WeakCurveEditor,
			FControlPointArray{ ControlPoints[ControlPointIndex] },
			InBounds,
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, ControlPointIndex](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{ OnMoveControlPoint({ ControlPointIndex }, InNewControlPointPositions, EPropertyChangeType::Interactive); }
			),
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, ControlPointIndex](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{ OnMoveControlPoint({ ControlPointIndex }, InNewControlPointPositions, EPropertyChangeType::ValueSet); }
			)
		);
		DelayedDragData->ActiveOperation.Emplace(MoveTemp(Op), LOCTEXT("MoveControlPoint", "Move control point"));
		DelayedDragData->PointDragTangentMirrorOperation = FLatticePointTangentsMirrorOp::MakeFromDraggedControlPoint(
			ControlPointIndex, GetDeformer(), *WeakCurveEditor.Pin()
			);
	}

	if (InHoverState.HoveredEdge)
	{
		const int32 EdgeIndex = *InHoverState.HoveredEdge;
		const auto[Start, End] = GetDeformer().GetEdgeIndices(EdgeIndex);
		TUniquePtr<FLatticeDragOp> Op = MakeUnique<FLatticeDragOp_MoveControlPoints>(
			WeakCurveEditor,
			FControlPointArray{ ControlPoints[Start], ControlPoints[End] },
			InBounds,
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, Start, End](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{ OnMoveEdge({ Start, End }, InNewControlPointPositions, EPropertyChangeType::Interactive); }
			),
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, Start, End](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{ OnMoveEdge({ Start, End }, InNewControlPointPositions, EPropertyChangeType::ValueSet); }
			)
		);
		DelayedDragData->ActiveOperation.Emplace(MoveTemp(Op), LOCTEXT("MoveEdge", "Move edge"));
		DelayedDragData->EdgeDragTangentMirrorOperation = FLatticeEdgeTangentsMirrorOp::MakeFromDraggedEdge(
			EdgeIndex, GetDeformer(), *WeakCurveEditor.Pin()
			);
	}

	if (InHoverState.HoveredCell)
	{
		const auto[TopLeft, TopRight, BottomRight, BottomLeft] = GetDeformer().GetCellIndices(*InHoverState.HoveredCell);
		TUniquePtr<FLatticeDragOp> Op = MakeUnique<FLatticeDragOp_MoveControlPoints>(
			WeakCurveEditor,
			FControlPointArray{ ControlPoints[TopLeft], ControlPoints[TopRight], ControlPoints[BottomRight], ControlPoints[BottomLeft] },
			InBounds,
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, TopLeft, TopRight, BottomRight, BottomLeft](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{
					OnSetControlPoints({ TopLeft, TopRight, BottomRight, BottomLeft }, InNewControlPointPositions, EPropertyChangeType::Interactive);
				}
			),
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, TopLeft, TopRight, BottomRight, BottomLeft](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{
					OnSetControlPoints({ TopLeft, TopRight, BottomRight, BottomLeft }, InNewControlPointPositions, EPropertyChangeType::ValueSet);
				}
			)
		);
		DelayedDragData->ActiveOperation.Emplace(MoveTemp(Op), LOCTEXT("MoveCell", "Move cell"));
	}
}

void FCurveEditorLatticeTool::OnMoveControlPoint(TConstArrayView<int32> InVertexIndices, TConstArrayView<FVector2D> InNewControlPointPositions, EPropertyChangeType::Type InChangeType)
{
	check(InVertexIndices.Num() == 1 && InNewControlPointPositions.Num() == 1);
	TGuardValue Guard(LatticeDeformerState->bIsModifyingCurves, true);
	
	if (DelayedDragData->PointDragTangentMirrorOperation)
	{
		DelayedDragData->PointDragTangentMirrorOperation->OnMovePoint(InNewControlPointPositions[0]);
	}
	
	OnSetControlPoints(InVertexIndices, InNewControlPointPositions, InChangeType);
}

void FCurveEditorLatticeTool::OnMoveEdge(TConstArrayView<int32> InVertexIndices, TConstArrayView<FVector2D> InNewControlPointPositions, EPropertyChangeType::Type InChangeType)
{
	check(InVertexIndices.Num() == 2 && InNewControlPointPositions.Num() == 2);
	TGuardValue Guard(LatticeDeformerState->bIsModifyingCurves, true);
	
	if (DelayedDragData->EdgeDragTangentMirrorOperation)
	{
		DelayedDragData->EdgeDragTangentMirrorOperation->OnMoveEdge(InNewControlPointPositions);
	}

	OnSetControlPoints(InVertexIndices, InNewControlPointPositions, InChangeType);
}

void FCurveEditorLatticeTool::OnSetControlPoints(
	TConstArrayView<int32> InControlPointsToUpdate, TConstArrayView<FVector2D> InNewControlPoints, EPropertyChangeType::Type InChangeType
	)
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	const TOptional<FCurvePointSnapper> Snapper = CurveEditor ? FCurvePointSnapper::MakeSnapper(*CurveEditor) : TOptional<FCurvePointSnapper>{};
	if (!CurveEditor || !Snapper)
	{
		return;
	}
	
	TGuardValue Guard(LatticeDeformerState->bIsModifyingCurves, true);
	
	// Combining Handles & Keys into large arrays like this is significantly faster than feeding each key into SetKeyPositions separately.
	// For 9000 keys it goes from 2136 ms to 238 ms.
	struct FCurveChanges
	{
		TArray<FKeyHandle> Handles;
		TArray<FKeyPosition> Keys;
	};

	TMap<FCurveModelID, FCurveChanges> Changes;
	// Pre-allocating saves about 0.060ms
	for (const TPair<FCurveModelID, FKeyHandleSet>& Pair : CurveEditor->Selection.GetAll())
	{
		FCurveChanges& CurveChanges = Changes.Add(Pair.Key);
		CurveChanges.Handles.Reserve(Pair.Value.Num());
		CurveChanges.Keys.Reserve(Pair.Value.Num());
	}
	
	// The actual re-computation takes about 0.083 ms
	GetDeformer().UpdateControlPoints(InControlPointsToUpdate, InNewControlPoints,
		[&Snapper, &Changes](const FKeyInCurveId& Handle, const FVector2D& KeyPosition)
		{
			FCurveChanges& CurveChanges = Changes.FindOrAdd(Handle.CurveId);
			CurveChanges.Handles.Add(Handle.KeyId);
			CurveChanges.Keys.Add(
				Snapper->SnapKey(FKeyPosition{ KeyPosition.X, KeyPosition.Y })
				);
		});

	// FDragOpData has started a FScopedTransaction and will release it once dragging has stopped.
	UndoObject->Modify();
	UndoObject->SaveState(*CurveEditor, GetDeformer());

	// Some stats all with 9000 keys. Varying degree of changed keys, i.e. how far you move your mouse in quick succession.
	// Sorted by little to a lot of changes:
	// - SetKeyPositions: 4.299 ms		- Total: 4.533 ms
	// - SetKeyPositions 138.954 ms		- Total 139.229 ms
	// - SetKeyPositions 269.523 ms		- Total 269.811 ms
	// Conclusion: The following SetKeyPositions block is slow.
	for (auto It = Changes.CreateConstIterator(); It; ++It)
	{
		const FCurveChanges& Pair = It->Value;
		if (FCurveModel* Model = CurveEditor->FindCurve(It->Key); ensure(Model))
		{
			Model->Modify();
			Model->SetKeyPositions(Pair.Handles, Pair.Keys, InChangeType);
		}
	}
}

void FCurveEditorLatticeTool::MoveEdgeToOpposite(int32 InEdgeIndex)
{
	TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	const FLatticeDeformer2D& Deformer = GetDeformer();
	// At time of implementation, we only have a single cell. Should that change, adjust this implementation.
	if (Deformer.NumCells() != 1 || !CurveEditor)
	{
		return;
	}

	const ELatticeEdgeType EdgeType = GetEdgeTypeFromIndexInSingleCellGrid(InEdgeIndex);
	if (EdgeType != ELatticeEdgeType::Top && EdgeType != ELatticeEdgeType::Bottom)
	{
		return;
	}
	
	const ELatticeEdgeType OppositeEdge = GetOppositeEdge(EdgeType);
	const int32 OppositeEdgeIndex = GetEdgeIndexInSingleCellGrid(OppositeEdge);
	const auto[MovedEdgeStartVertIdx, MovedEdgeEndVertIdx] = Deformer.GetEdgeIndices(OppositeEdgeIndex);
	const FLatticeControlEdge& Edge = Deformer.GetControlEdge(InEdgeIndex);
	const TArray<FVector2D, TInlineAllocator<2>> NewEdge = { Edge.Start(), Edge.End() };
	
	// OnSetControlPoints modifies the curves too late - MirrorTangents will already have modified them.
	const TConstArrayView<FKeyInCurveId> DeformerKeys = Deformer.GetKeyIdsInCell(0);
	ModifyCurves(DeformerKeys, *CurveEditor); 
	
	// Flatten tangents if moving top or bottom edge...
	TOptional<FLatticeEdgeTangentsMirrorOp> MirrorOp = FLatticeEdgeTangentsMirrorOp::MakeFromDraggedEdge(
		OppositeEdgeIndex, GetDeformer(), *WeakCurveEditor.Pin()
		);
	// Even though we've checked that we're moving a top or bottom edge, the mirror op can still be unset if all keys are set to auto interpolate.
	if (MirrorOp) 
	{
		MirrorOp->OnMoveEdge(NewEdge);
	}
	// ... then move the grid
	OnSetControlPoints({ MovedEdgeStartVertIdx, MovedEdgeEndVertIdx }, NewEdge, EPropertyChangeType::ValueSet);
}

void FCurveEditorLatticeTool::MirrorGrid()
{
	TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	const FLatticeDeformer2D& Deformer = GetDeformer();
	// At time of implementation, we only have a single cell. Should that change, adjust this implementation.
	if (Deformer.NumCells() != 1 || !CurveEditor)
	{
		return;
	}

	const TConstArrayView<FKeyInCurveId> DeformerKeys = Deformer.GetKeyIdsInCell(0);
	ModifyCurves(DeformerKeys, *CurveEditor); // OnSetControlPoints modifies the curves too late - MirrorTangents will already have modified them.

	// 1. Mirror all the keys
	const TMap<FCurveModelID, TArray<FKeyHandle>> SplitCurves = SplitKeysInCurves(DeformerKeys);
	CurveEditor::MirrorOnMidpoint(SplitCurves, *CurveEditor, [&CurveEditor](
		TConstArrayView<FKeyHandle> Keys, const FCurveModelID& CurveId, double Min, double Max, double Midpoint)
		{
			CurveEditor::MirrorTangents(Keys, CurveId, Min, Max, Midpoint, *CurveEditor);
			CurveEditor::MirrorKeyPositions(Keys, CurveId, Min, Max, Midpoint, *CurveEditor);
		});

	// 2. Recompute lattice grid
	// This will calculate a new rectangular grid around the points. Instead, we could try to preserve the existing shape... but nobody cares, so lets not implement it.
	LatticeDeformerState.Reset();
	UpdateDeformerBounds(CurveEditor.ToSharedRef());
}

template <typename TCallback> requires std::is_invocable_r_v<bool, TCallback, const FLatticeHoverState&, const FLatticeBounds&>
bool FCurveEditorLatticeTool::ComputeHoverStateForLeftClick(
	const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent, TCallback&& InCallback
	)
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	if (!CurveEditor || !LatticeDeformerState.IsSet())
	{
		return false;
	}
	
	const FLatticeBounds Bounds = ComputeBounds(*CurveEditor);
	if (Bounds.bIsVisible && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const TArray<FVector2D> ControlPointsInSlate = ComputeDrawControlPoints(*CurveEditor);
		const FLatticeHoverState HoverState = ComputeLatticeHoverState(
			InViewContainerGeometry, InMouseEvent.GetScreenSpacePosition(),
			ControlPointsInSlate, ComputeDrawControlEdges(ControlPointsInSlate),
			GetDeformer().NumPointsInWidth(), GetDeformer().NumCells()
			);
		return InCallback(HoverState, Bounds);
	}

	return false;
}
	
void FCurveEditorLatticeTool::UnregisterTransactionStateChanged() const
{
	if (UTransBuffer* Transactor = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr)
	{
		Transactor->OnTransactionStateChanged().RemoveAll(this);
	}
}
}

#undef LOCTEXT_NAMESPACE