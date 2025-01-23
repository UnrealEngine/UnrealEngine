// Copyright Epic Games, Inc. All Rights Reserved.

#include "CurveEditorLatticeTool.h"

#include "CurveEditor.h"
#include "CurveEditorToolCommands.h"
#include "Drag/LatticeDragOp_MoveControlPoints.h"
#include "Internationalization/Text.h"
#include "Misc/CurvePointSnapper.h"
#include "Misc/LatticeDrawUtils.h"
#include "Misc/LatticeUtils.h"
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
		LatticeDeformerState->bHasRequestedRefresh = false;
		AdjustLatticeGridOrRecompute(CurveEditor.ToSharedRef());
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

FReply FCurveEditorLatticeTool::OnMouseButtonDown(
	TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& InMouseEvent
	)
{
	CancelDrag();
	
	if (const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin()
		; CurveEditor && LatticeDeformerState.IsSet())
	{
		const FLatticeBounds Bounds = ComputeBounds(*CurveEditor);
		if (Bounds.bIsVisible && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			const TArray<FVector2D> ControlPointsInSlate = ComputeDrawControlPoints(*CurveEditor);
			const FLatticeHoverState HoverState = ComputeLatticeHoverState(
				InViewContainerGeometry, InMouseEvent.GetScreenSpacePosition(),
				ControlPointsInSlate, ComputeDrawControlEdges(ControlPointsInSlate),
				GetDeformer().NumPointsInWidth(), GetDeformer().NumCells()
				);
			if (HoverState.IsHovered())
			{
				DelayedDragData.Emplace(
					InMouseEvent.GetScreenSpacePosition(),
					InMouseEvent.GetEffectingButton(),
					Bounds,
					HoverState
					);
				return FReply::Handled().CaptureMouse(InOwningWidget).PreventThrottling();
			}
		}
	}
	
	return FReply::Unhandled();
}

FReply FCurveEditorLatticeTool::OnMouseButtonUp(
	TSharedRef<SWidget> InOwningWidget, const FGeometry& InViewContainerGeometry, const FPointerEvent& MouseEvent
	)
{
	FReply Reply = FReply::Handled();
	if (DelayedDragData.IsSet())
	{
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
			DelayedDragData->ActiveOperation.Emplace(
				CreateDragDrop(DelayedDragData->Bounds, DelayedDragData->HoverState),
				LOCTEXT("LatticeChangeKeys", "Lattice keys")
				);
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
}

void FCurveEditorLatticeTool::OnToolDeactivated()
{
	// Don't clear the data - if the user activates after deactivating without changing the selected keys, we'll show them what they last had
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

void FCurveEditorLatticeTool::UpdateDeformerBounds(const TSharedRef<FCurveEditor>& InCurveEditor)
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

		FScopedTransaction Transaction(TEXT("CurveEditorLatticeTool"), LOCTEXT("SetSelection", "Set lattice selection"), nullptr);
		UndoObject->Modify();
		UndoObject->SaveState(*InCurveEditor, GetDeformer());
	}
}

void FCurveEditorLatticeTool::OnCurvesModified()
{
	// The modification was driven by us?
	LatticeDeformerState->bHasRequestedRefresh = !LatticeDeformerState->bIsModifyingCurves;
}

void FCurveEditorLatticeTool::AdjustLatticeGridOrRecompute(const TSharedRef<FCurveEditor>& InCurveEditor)
{
	checkSlow(LatticeDeformerState);
	
	// If the selection has changed completely, then refitting the pre-existing lattice makes no sense.
	const bool bHasSelectionChanged = SelectionSerialNumber != InCurveEditor->Selection.GetSerialNumber();
	if (bHasSelectionChanged)
	{
		// This will calculate a new rectangular grid around the points.
		// Instead, we could try to preserve the existing shape by just moving it over the moved keys, provided it still fits.
		LatticeDeformerState.Reset();
		UpdateDeformerBounds(InCurveEditor);
	}
	else
	{
		if (GUndo)
		{
			UndoObject->Modify();
			UndoObject->SaveState(*InCurveEditor, GetDeformer());
		}
		
		const TArray<FVector2D> TranslatedControlPoints = PlaceLatticeGridOverNewKeyPositions(GetDeformer(), *InCurveEditor);
		checkSlow(TranslatedControlPoints.Num() == GetDeformer().GetControlPoints().Num());
		for (int32 Index = 0; Index < TranslatedControlPoints.Num(); ++Index)
		{
			const FVector2D& UpdatedControlPoint = TranslatedControlPoints[Index];
			const TConstArrayView<FVector2D> DummyView(&UpdatedControlPoint, 1);
			GetDeformer().SetControlsPointNoRecompute({ Index }, DummyView);
		}
	}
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
	
TUniquePtr<FLatticeDragOp> FCurveEditorLatticeTool::CreateDragDrop(const FLatticeBounds& InBounds, const FLatticeHoverState& InHoverState)
{
	const TConstArrayView<FVector2D> ControlPoints = GetDeformer().GetControlPoints();
	if (InHoverState.HoveredControlPoint)
	{
		const int32 ControlPointIndex = *InHoverState.HoveredControlPoint;
		return MakeUnique<FLatticeDragOp_MoveControlPoints>(
			WeakCurveEditor,
			FControlPointArray{ ControlPoints[ControlPointIndex] },
			InBounds,
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, ControlPointIndex](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{
					OnSetControlPoints({ ControlPointIndex }, InNewControlPointPositions);
				}
			)
		);
	}

	if (InHoverState.HoveredEdge)
	{
		const auto[Start, End] = GetDeformer().GetEdgeIndices(*InHoverState.HoveredEdge);
		return MakeUnique<FLatticeDragOp_MoveControlPoints>(
			WeakCurveEditor,
			FControlPointArray{ ControlPoints[Start], ControlPoints[End] },
			InBounds,
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, Start, End](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{
					OnSetControlPoints({ Start, End }, InNewControlPointPositions);
				}
			)
		);
	}

	if (InHoverState.HoveredCell)
	{
		const auto[TopLeft, TopRight, BottomRight, BottomLeft] = GetDeformer().GetCellIndices(*InHoverState.HoveredCell);
		return MakeUnique<FLatticeDragOp_MoveControlPoints>(
			WeakCurveEditor,
			FControlPointArray{ ControlPoints[TopLeft], ControlPoints[TopRight], ControlPoints[BottomRight], ControlPoints[BottomLeft] },
			InBounds,
			FLatticeDragOp_MoveControlPoints::FOnControlPointsMoved::CreateLambda(
				[this, TopLeft, TopRight, BottomRight, BottomLeft](const TConstArrayView<FVector2D>& InNewControlPointPositions)
				{
					OnSetControlPoints({ TopLeft, TopRight, BottomRight, BottomLeft }, InNewControlPointPositions);
				}
			)
		);
	}

	checkNoEntry();
	return nullptr;
}

void FCurveEditorLatticeTool::OnSetControlPoints(TConstArrayView<int32> InControlPointsToUpdate, TConstArrayView<FVector2D> InNewControlPoints)
{
	const TSharedPtr<FCurveEditor> CurveEditor = WeakCurveEditor.Pin();
	const TOptional<FCurvePointSnapper> Snapper = CurveEditor ? FCurvePointSnapper::MakeSnapper(*CurveEditor) : TOptional<FCurvePointSnapper>{};
	if (!CurveEditor || !Snapper)
	{
		return;
	}
	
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
	TGuardValue Guard(LatticeDeformerState->bIsModifyingCurves, true);
	for (auto It = Changes.CreateConstIterator(); It; ++It)
	{
		const FCurveChanges& Pair = It->Value;
		if (FCurveModel* Model = CurveEditor->FindCurve(It->Key); ensure(Model))
		{
			Model->Modify();
			Model->SetKeyPositions(Pair.Handles, Pair.Keys);
		}
	}
}
}

#undef LOCTEXT_NAMESPACE