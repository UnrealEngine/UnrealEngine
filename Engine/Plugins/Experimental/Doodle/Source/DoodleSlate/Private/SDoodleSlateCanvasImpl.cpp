// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDoodleSlateCanvasImpl.h"
#include "Algo/IndexOf.h"
#include "Brushes/SlateBorderBrush.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleSlateCanvasDrawer.h"
#include "DoodleSlatePreviewCanvasDrawer.h"
#include "DoodleView.h"
#include "DoodleViewFunctions.h"
#include "Engine/Engine.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/EnumerateRange.h"
#include "Misc/Zip.h"
#include "RenderingThread.h"
#include "Styling/StyleColors.h"

#define LOCTEXT_NAMESPACE "SDoodleSlateCanvas"

namespace UE::Doodle
{
namespace Private
{
namespace
{

FViewport MakeViewport(const FGeometry& InGeometry)
{
	return {
		.Position = FVector2f::ZeroVector,
		.Size = FVector2f(InGeometry.GetLocalSize())
	};
}

FBox2f GeometryBoxToLocal(const FSlateSceneDrawParams& InDrawParams, const FBox2f& InBox)
{
	if (InBox.bIsValid)
	{
		return FBox2f(InBox.Min * InDrawParams.GeometryScale + InDrawParams.GeometryOffset, InBox.Max * InDrawParams.GeometryScale + InDrawParams.GeometryOffset);
	}
	return FBox2f(ForceInit);
}

FBox2f LocalBoxToGeometry(const FSlateSceneDrawParams& InDrawParams, const FBox2f& InBox)
{
	if (InBox.bIsValid && !FMath::IsNearlyZero(InDrawParams.GeometryScale))
	{
		const float InvScale = 1.f / InDrawParams.GeometryScale;
		return FBox2f((InBox.Min - InDrawParams.GeometryOffset) * InvScale, (InBox.Max - InDrawParams.GeometryOffset) * InvScale);
	}
	return FBox2f(ForceInit);
}

/** Updates the selected primitives for the canvas drawer */
void UpdateSelectedPrimitives(FSlateSceneInstance& Instance, const TSet<FGuid>& InSelectedIds)
{
	if (!Instance.CanvasDrawer.IsValid())
	{
		return;
	}

	TArray<int32> SelectedPrimitives;
	SelectedPrimitives.Reserve(InSelectedIds.Num());

	const TConstArrayView<FBox2f> BoundingBoxes = Instance.GeometryScene->PrimitiveBoundingBoxes;

	Instance.SelectionBoundingBox = FBox2f(ForceInit);
	for (TConstEnumerateRef<FGuid> PrimitiveId : EnumerateRange(Instance.GeometryPrimitives.Ids))
	{
		if (InSelectedIds.Contains(*PrimitiveId))
		{
			SelectedPrimitives.Add(PrimitiveId.GetIndex());
			if (ensure(BoundingBoxes.IsValidIndex(PrimitiveId.GetIndex())))
			{
				Instance.SelectionBoundingBox += BoundingBoxes[PrimitiveId.GetIndex()];
			}
		}
	}

	ENQUEUE_RENDER_COMMAND(DoodleSlateSceneSelectionUpdate)(
		[CanvasDrawerWeak=Instance.CanvasDrawer->AsWeak(), SelectedPrimitives=MoveTemp(SelectedPrimitives)](FRHICommandListImmediate& RHICmdList) mutable
		{
			if (TSharedPtr<FSlateCanvasDrawerBase> Drawer = CanvasDrawerWeak.Pin())
			{
				Drawer->SetSelectedPrimitives_RenderThread(MoveTemp(SelectedPrimitives));
			}
		});
}

/**
 * Paints the scene instance by first conditionally updating its elements.
 * Returns whether the geometry scene was rebuilt, which is what invalidates anything indexing into it.
 */
bool PaintSceneInstance(FSlateWindowElementList& OutDrawElements
	, FSlateSceneInstance& Instance
	, const FDoodleScene& InSourceScene
	, const FDoodleViewBox& InViewBox
	, FSlateSceneDrawParams InDrawParams
	, const FGeometryOptions& InOptions
	, int32 InLayerId)
{
	if (!Instance.CanvasDrawer.IsValid())
	{
		return false;
	}

	const FViewTransform ViewTransform(
		{
			.ViewBox = InViewBox,
			.Viewport = InDrawParams.Viewport,
			.SizeMode = InDrawParams.SizeMode
		});

	const FViewTransform GeometryTransform = MakeGeometryTransform(ViewTransform);
	InDrawParams.GeometryScale = ViewTransform.GetScalarScale();
	InDrawParams.GeometryOffset = ViewTransform.TransformPoint(ViewTransform.GetViewBox().Position);

	const bool bSceneStructureChanged = !Instance.SceneChangeId.IsSet() || InSourceScene.GetChangeId() != *Instance.SceneChangeId;
	const bool bGeometryTransformChanged = !Instance.GeometryTransform.IsSet() || !Instance.GeometryTransform->Equals(GeometryTransform);
	const bool bDrawParamsChanged = !Instance.DrawParams.Equals(InDrawParams);

	Instance.SceneChangeId = InSourceScene.GetChangeId();
	Instance.DrawParams = InDrawParams;
	Instance.GeometryTransform = GeometryTransform;

	if (bSceneStructureChanged)
	{
		Instance.ViewScene = InSourceScene;
		GatherGeometryScenePrimitives(Instance.GeometryPrimitives, InSourceScene);
	}

	const bool bGeometryRebuilt = bSceneStructureChanged || bGeometryTransformChanged;
	if (bGeometryRebuilt)
	{
		// Transform points and vectors from scene into TransformedScene
		ViewTransformScene(Instance.ViewScene, InSourceScene, GeometryTransform);

		// Built into a scene of its own rather than over the last one, which the drawer may still be reading
		const TSharedRef<FGeometryScene> GeometryScene = MakeShared<FGeometryScene>();
		BuildGeometryScene(*GeometryScene, Instance.GeometryCache, Instance.GeometryPrimitives, Instance.ViewScene, InOptions);

		Instance.GeometryScene = GeometryScene;

		ENQUEUE_RENDER_COMMAND(DoodleSlateSceneGeometryUpdate)(
			[CanvasDrawerWeak=Instance.CanvasDrawer->AsWeak(), GeometryScene=Instance.GeometryScene](FRHICommandListImmediate& RHICmdList) mutable
			{
				if (TSharedPtr<FSlateCanvasDrawerBase> Drawer = CanvasDrawerWeak.Pin())
				{
					Drawer->SetGeometryScene_RenderThread(MoveTemp(GeometryScene));
				}
			});
	}

	if (bSceneStructureChanged || bGeometryTransformChanged || bDrawParamsChanged)
	{
		ENQUEUE_RENDER_COMMAND(DoodleSlateSceneDrawParamsUpdate)(
			[CanvasDrawerWeak=Instance.CanvasDrawer->AsWeak(), DrawParams=Instance.DrawParams](FRHICommandListImmediate& RHICmdList) mutable
			{
				if (TSharedPtr<FSlateCanvasDrawerBase> Drawer = CanvasDrawerWeak.Pin())
				{
					Drawer->SetDrawParams_RenderThread(MoveTemp(DrawParams));
				}
			});
	}

	FSlateDrawElement::MakeCustom(OutDrawElements, InLayerId, Instance.CanvasDrawer);

	return bGeometryRebuilt;
}

/** Paints the selection box, given in the canvas' local space */
void PaintSelectionBox(const FBox2f& InLocalBox, const FSlateSceneDrawParams& InDrawParams, const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId)
{
	// Ensure that the box also considers the outline thickness of the selections so that these don't leak out.
	const FBox2f Box = InLocalBox.ExpandBy(static_cast<float>(InDrawParams.SelectionOutlineThickness + 1));

	const FSlateBorderBrush SelectionBrush(NAME_None, FMargin(2.f));

	FSlateDrawElement::MakeBox(OutDrawElements
		, InLayerId
		, InAllottedGeometry.ToPaintGeometry(Box.GetSize(), FSlateLayoutTransform(1.f, Box.Min))
		, &SelectionBrush
		, ESlateDrawEffect::None
		, InDrawParams.SelectionOutlineColor);
}

/** Hands a dropped drawer to the render thread, which releases it once it is done with any command still referencing it */
void ReleaseCanvasDrawer(TSharedPtr<FSlateCanvasDrawerBase>&& InCanvasDrawer)
{
	if (!InCanvasDrawer.IsValid())
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(DoodleSlateCanvasDrawerRelease)(
		[CanvasDrawer=MoveTemp(InCanvasDrawer)](FRHICommandListImmediate& RHICmdList) mutable
		{
			CanvasDrawer.Reset();
		});
}

} // Anonymous namespace
} // Private

TSharedRef<SSlateCanvas> SSlateCanvas::New()
{
	return MakeShared<SSlateCanvasImpl>();
}

SSlateCanvasImpl::SSlateCanvasImpl()
	: CurrentTool(FSlateDefaultTool())
{
}

SSlateCanvasImpl::~SSlateCanvasImpl()
{
	for (FSlateCanvasSceneEntry& SceneEntry : SceneEntries)
	{
		Private::ReleaseCanvasDrawer(MoveTemp(SceneEntry.Instance.CanvasDrawer));
	}
	Private::ReleaseCanvasDrawer(MoveTemp(PreviewInstance.CanvasDrawer));
}

void SSlateCanvasImpl::Construct(const FArguments& InArgs)
{
	PreviewInstance.CanvasDrawer = MakeShared<FSlatePreviewCanvasDrawer>();

	VisitScenesDelegate  = InArgs._VisitScenes;
	OnModifyScenes       = InArgs._OnModifyScenes;
	OnBeginMoveSelection = InArgs._OnBeginMoveSelection;
	OnEndMoveSelection   = InArgs._OnEndMoveSelection;
	DesiredSize          = InArgs._DesiredSize;
	SizeMode             = InArgs._SizeMode;
	ViewBoxAttribute     = InArgs._ViewBox;
	SelectionColor       = InArgs._SelectionColor;

	ResetDrawOrder();
}

void SSlateCanvasImpl::SetCinematicMode(bool bInCinematicMode)
{
	bCinematicMode = bInCinematicMode;
}

void SSlateCanvasImpl::SetCurrentTool(FSlateTool&& InTool)
{
	if (CurrentTool.IsActive())
	{
		ResetPreviewScene();
		CurrentTool.End(MakeToolContext());
	}
	CurrentTool = MoveTemp(InTool);
}

void SSlateCanvasImpl::SetToolBrushStyle(FBrushStyle InBrushStyle)
{
	BrushStyle = MoveTemp(InBrushStyle);
}

void SSlateCanvasImpl::RemoveSelectedPrimitives()
{
	if (SelectedIds.IsEmpty())
	{
		return;
	}

	ModifyScenes(LOCTEXT("RemoveSelected", "Remove Selected"),
		[&SelectedIds=SelectedIds](FDoodleScene& InScene)
		{
			return RemovePrimitives(InScene, SelectedIds);
		});

	SetSelectedPrimitives(TSet<FGuid>());
}

void SSlateCanvasImpl::RefreshScenes()
{
	bool bScenesChanged = false;

	TArray<FSlateCanvasSceneEntry> PreviousEntries = MoveTemp(SceneEntries);
	SceneEntries.Reset();

	if (VisitScenesDelegate.IsBound())
	{
		VisitScenesDelegate.Execute(
			[this, &PreviousEntries, &bScenesChanged](const FSlateCanvasScene& InScene)
			{
				if (!InScene.SceneObject.ResolveObjectPtr())
				{
					return;
				}

				FSlateCanvasSceneEntry SceneEntry;

				const int32 PreviousIndex = Algo::IndexOfByPredicate(PreviousEntries,
					[&InScene](const FSlateCanvasSceneEntry& InEntry)
					{
						return InEntry.CanvasScene.SceneObject == InScene.SceneObject;
					});

				if (PreviousIndex != INDEX_NONE)
				{
					SceneEntry = MoveTemp(PreviousEntries[PreviousIndex]);
					PreviousEntries.RemoveAtSwap(PreviousIndex, EAllowShrinking::No);
				}
				else
				{
					SceneEntry.Instance.CanvasDrawer = MakeShared<FSlateCanvasDrawer>();
					bScenesChanged = true;
				}

				const bool bActive = InScene.bActive;
				bScenesChanged |= SceneEntry.bActive != bActive;

				SceneEntry.CanvasScene = InScene;
				SceneEntry.bActive = bActive;

				SceneEntries.Add(MoveTemp(SceneEntry));
			});
	}

	bScenesChanged |= !PreviousEntries.IsEmpty();

	for (FSlateCanvasSceneEntry& RemovedEntry : PreviousEntries)
	{
		Private::ReleaseCanvasDrawer(MoveTemp(RemovedEntry.Instance.CanvasDrawer));
	}

	if (bScenesChanged && !SelectedIds.IsEmpty())
	{
		SetSelectedPrimitives(TSet<FGuid>());
	}
}

void SSlateCanvasImpl::ResetDrawOrder()
{
	RefreshScenes();

	CurrentDrawOrder = 0;

	for (const FSlateCanvasSceneEntry& SceneEntry : SceneEntries)
	{
		if (!SceneEntry.CanvasScene.bActive)
		{
			continue;
		}

		const UDoodleSceneObject* const SceneObject = SceneEntry.CanvasScene.SceneObject.ResolveObjectPtr();
		if (!SceneObject)
		{
			continue;
		}

		const FDoodleScene& Scene = SceneObject->GetScene();
		if (GetPrimitiveCount(Scene) == 0)
		{
			continue;
		}

		ForEachPrimitiveDescs(Scene,
			[&CurrentDrawOrder=CurrentDrawOrder](const FDoodlePrimitiveDescs& InDescs)
			{
				for (uint32 DrawOrder : InDescs.GetDrawOrders())
				{
					CurrentDrawOrder = FMath::Max(CurrentDrawOrder, DrawOrder);
				}
			});
	}
}

FDoodleScene& SSlateCanvasImpl::GetPreviewScene()
{
	return PreviewScene;
}

FPrimitiveDesc SSlateCanvasImpl::CreatePrimitiveDesc()
{
	FPrimitiveDesc PrimitiveDesc;
	PrimitiveDesc.DrawOrder = ++CurrentDrawOrder;
	return PrimitiveDesc;
}

FBrushStyle SSlateCanvasImpl::GetBrushStyle() const
{
	return BrushStyle;
}

void SSlateCanvasImpl::ModifyScenes(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc)
{
	OnModifyScenes.ExecuteIfBound(MoveTemp(InDescription), InFunc);
}

const TSet<FGuid>& SSlateCanvasImpl::GetSelectedPrimitives() const
{
	return SelectedIds;
}

void SSlateCanvasImpl::SetSelectedPrimitives(TSet<FGuid> InPrimitiveIds)
{
	SelectedIds = MoveTemp(InPrimitiveIds);

	for (FSlateCanvasSceneEntry& SceneEntry : SceneEntries)
	{
		Private::UpdateSelectedPrimitives(SceneEntry.Instance, SelectedIds);
	}
}

FBox2f SSlateCanvasImpl::GetSelectionBox() const
{
	FBox2f SelectionBox(ForceInit);

	for (const FSlateCanvasSceneEntry& SceneEntry : SceneEntries)
	{
		if (SceneEntry.bActive && SceneEntry.Instance.SelectionBoundingBox.bIsValid)
		{
			SelectionBox += Private::GeometryBoxToLocal(SceneEntry.Instance.DrawParams, SceneEntry.Instance.SelectionBoundingBox);
		}
	}

	return SelectionBox;
}

void SSlateCanvasImpl::ForEachPrimitiveOverlapping(const FBox2f& InLocalBox, TFunctionRef<bool(const FGuid&)> InFunc) const
{
	// Reverse order so that the topmost scene is hit first, matching the reverse draw order within a scene
	for (const FSlateCanvasSceneEntry& SceneEntry : ReverseIterate(SceneEntries))
	{
		if (!SceneEntry.bActive)
		{
			continue;
		}

		bool bContinue = true;

		ForEachOverlappingPrimitive(*SceneEntry.Instance.GeometryScene
			, SceneEntry.Instance.GeometryPrimitives
			, Private::LocalBoxToGeometry(SceneEntry.Instance.DrawParams, InLocalBox)
			, [&InFunc, &bContinue](const FGuid& InPrimitiveId)->bool
			{
				bContinue = InFunc(InPrimitiveId);
				return bContinue;
			});

		if (!bContinue)
		{
			break;
		}
	}
}

void SSlateCanvasImpl::BeginMoveSelection()
{
	OnBeginMoveSelection.ExecuteIfBound();
}

void SSlateCanvasImpl::EndMoveSelection()
{
	OnEndMoveSelection.ExecuteIfBound();
}

void SSlateCanvasImpl::Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	Super::Tick(InAllottedGeometry, InCurrentTime, InDeltaTime);
	RefreshScenes();
	PollStylusStroke();
}

int32 SSlateCanvasImpl::OnPaint(const FPaintArgs& InArgs
	, const FGeometry& InAllottedGeometry
	, const FSlateRect& InCullingRect
	, FSlateWindowElementList& OutDrawElements
	, int32 InLayerId
	, const FWidgetStyle& InWidgetStyle
	, bool bInParentEnabled) const
{
	const FSlateSceneDrawParams DrawParams = MakeDrawParams(InAllottedGeometry, InCullingRect);
	const FDoodleViewBox ViewBox = GetViewBox();

	for (FSlateCanvasSceneEntry& SceneEntry : SceneEntries)
	{
		const UDoodleSceneObject* const SceneObject = SceneEntry.CanvasScene.SceneObject.ResolveObjectPtr();
		if (!SceneObject || FMath::IsNearlyZero(SceneObject->GetGlobalOpacity()))
		{
			continue;
		}

		FSlateSceneDrawParams SceneDrawParams = DrawParams;
		SceneDrawParams.GlobalOpacity = SceneObject->GetGlobalOpacity();

		FGeometryOptions GeometryOptions;
		if (Private::PaintSceneInstance(OutDrawElements, SceneEntry.Instance, SceneObject->GetScene(), ViewBox, SceneDrawParams, GeometryOptions, ++InLayerId))
		{
			// The selection indexes into the geometry scene, so it only stays valid for the one it was taken against
			Private::UpdateSelectedPrimitives(SceneEntry.Instance, SelectedIds);
		}
	}

	// Paint selection box if valid
	if (DrawParams.bDrawSelectionOutline)
	{
		const FBox2f SelectionBox = GetSelectionBox();
		if (SelectionBox.bIsValid)
		{
			Private::PaintSelectionBox(SelectionBox, DrawParams, InAllottedGeometry, OutDrawElements, ++InLayerId);
		}
	}

	if (CurrentTool.IsActive())
	{
		FGeometryOptions GeometryOptions;
		GeometryOptions.bPreview = true;
		Private::PaintSceneInstance(OutDrawElements, PreviewInstance, PreviewScene, ViewBox, DrawParams, GeometryOptions, ++InLayerId);
	}

	if (!bCinematicMode)
	{
		InLayerId = CurrentTool.Paint(MakeToolPaintArgs(InAllottedGeometry, OutDrawElements, ++InLayerId));
	}

	return InLayerId;
}

FVector2D SSlateCanvasImpl::ComputeDesiredSize(float InLayoutScaleMultiplier) const
{
	if (DesiredSize.IsSet())
	{
		return FVector2D(DesiredSize.Get());
	}
	return FVector2D(GetViewBox().Size);
}

FReply SSlateCanvasImpl::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	StylusStroke.EnsureRegistered(SharedThis(this));

	UpdateCursorPosition(InGeometry, InMouseEvent);

	// The packet stream already opened the stroke, which leaves the tool active. Only capture mouse.
	if (StylusStroke.IsStrokeActive())
	{
		return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
	}

	if (CurrentTool.IsActive())
	{
		return FReply::Unhandled();
	}

	ResetPrimitives(PreviewScene);

	CurrentTool.Start(MakeToolContext(InGeometry, InMouseEvent));

	return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
}

FReply SSlateCanvasImpl::OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return OnMouseButtonDown(InGeometry, InMouseEvent);
}

void SSlateCanvasImpl::OnMouseEnter(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	Super::OnMouseEnter(InGeometry, InMouseEvent);

	if (ShouldProcessMouseEvent(InMouseEvent))
	{
		UpdateCursorPosition(InGeometry, InMouseEvent);
	}
}

FReply SSlateCanvasImpl::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!ShouldProcessMouseEvent(InMouseEvent))
	{
		return FReply::Unhandled();
	}

	StylusStroke.EnsureRegistered(SharedThis(this));

	UpdateCursorPosition(InGeometry, InMouseEvent);

	// The packets handle the movement better than mouse move.
	if (StylusStroke.IsStrokeActive())
	{
		PollStylusStroke();
		return FReply::Handled();
	}

	if (!IsToolDriving(InMouseEvent))
	{
		return FReply::Unhandled();
	}

	CurrentTool.Update(MakeToolContext(InGeometry, InMouseEvent));

	return FReply::Handled();
}

FReply SSlateCanvasImpl::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	// Stylus packet stream closes its own stroke. Only need to release capture.
	if (StylusStroke.IsStrokeActive())
	{
		PollStylusStroke();
		return FReply::Handled().ReleaseMouseCapture();
	}

	if (!IsToolDriving(InMouseEvent))
	{
		return FReply::Unhandled().ReleaseMouseCapture();
	}

	UpdateCursorPosition(InGeometry, InMouseEvent);

	FinishStroke(MakeToolContext(InGeometry, InMouseEvent));

	return FReply::Handled().ReleaseMouseCapture();
}

void SSlateCanvasImpl::OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent)
{
	// A stylus stroke ends the tool when processing packets.
	if (StylusStroke.IsStrokeActive())
	{
		return;
	}

	CurrentTool.End(MakeToolContext());
	ResetPrimitives(PreviewScene);
}

FCursorReply SSlateCanvasImpl::OnCursorQuery(const FGeometry& InGeometry, const FPointerEvent& InCursorEvent) const
{
	const EMouseCursor::Type CursorQuery = bCinematicMode ? EMouseCursor::Default : CurrentTool.CursorQuery();
	return FCursorReply::Cursor(CursorQuery);
}

bool SSlateCanvasImpl::ShouldProcessMouseEvent(const FPointerEvent& InMouseEvent) const
{
	// Only process mouse events when no mouse has been captured,
	// or if the mouse has been captured that it matches the user and pointer index that captured it.
	return !HasMouseCapture() || HasMouseCaptureByUser(InMouseEvent.GetUserIndex(), InMouseEvent.GetPointerIndex());
}

bool SSlateCanvasImpl::IsToolDriving(const FPointerEvent& InMouseEvent) const
{
	return CurrentTool.IsActive() && HasMouseCaptureByUser(InMouseEvent.GetUserIndex(), InMouseEvent.GetPointerIndex());
}

void SSlateCanvasImpl::FinishStroke(const FSlateToolContext& InContext)
{
	CurrentTool.Commit(InContext);

	if (GetPrimitiveCount(PreviewScene) > 0)
	{
		ModifyScenes(LOCTEXT("DrawOnCanvas", "Draw on Canvas"),
			[This=this](FDoodleScene& InScene)
			{
				FDoodleScene Primitives = This->PreviewScene;
				return AppendPrimitives(InScene, MoveTemp(Primitives));
			});
	}

	ResetPreviewScene();
	CurrentTool.End(InContext);

	StylusStroke.ClearPoints();
	LastStylusToolPoint.Reset();
}

void SSlateCanvasImpl::BeginStylusStroke(FVector2f InCanvasPoint)
{
	if (CurrentTool.IsActive())
	{
		if (StylusStroke.IsStrokeActive())
		{
			EndStylusStroke();
		}
		else
		{
			ResetPreviewScene();
			CurrentTool.End(MakeToolContext());
		}
	}

	ResetPrimitives(PreviewScene);

	FSlateToolContext Context = MakeToolContext();
	Context.Point = MakeViewTransform(GetPaintSpaceGeometry()).InverseTransformPoint(InCanvasPoint);
	Context.CanvasPoint = InCanvasPoint;

	CurrentTool.Start(Context);

	// Anchored on the start so that the first update measures the movement from where the stroke began
	LastStylusToolPoint = Context.Point;
	StylusStroke.BeginStroke();

	Invalidate(EInvalidateWidgetReason::Paint);
}

void SSlateCanvasImpl::EndStylusStroke()
{
	if (CurrentTool.IsActive())
	{
		FinishStroke(MakeStylusToolContext());
	}
}

void SSlateCanvasImpl::PollStylusStroke()
{
	if (StylusStroke.IsRegistered())
	{
		StylusStroke.ProcessPackets(GetPaintSpaceGeometry(),
			[This=this](EStylusStrokePhase InPhase, FVector2f InLocalPosition)
			{
				switch (InPhase)
				{
				case EStylusStrokePhase::Began:
					This->CursorPosition = InLocalPosition;

					// Only take the stroke if under this widget, as the source covers the entire window, not only this widget.
					if (This->IsHovered())
					{
						This->BeginStylusStroke(InLocalPosition);
					}
					break;

				case EStylusStrokePhase::Moved:
					This->CursorPosition = InLocalPosition;
					break;

				case EStylusStrokePhase::Ended:
					This->EndStylusStroke();
					break;
				}
			});
	}

	if (StylusStroke.IsStrokeActive() && StylusStroke.HasStrokePoints())
	{
		CurrentTool.Update(MakeStylusToolContext());
	}
}

void SSlateCanvasImpl::UpdateCursorPosition(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	CursorPosition = FVector2f(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
}

ESizeMode SSlateCanvasImpl::GetSizeMode() const
{
	return SizeMode.Get(ESizeMode::Stretch);
}

FDoodleViewBox SSlateCanvasImpl::GetViewBox() const
{
	return ViewBoxAttribute.Get(FDoodleViewBox
		{
			.Position = FVector2f::ZeroVector,
			.Size = FVector2f(1920.f, 1080.f)
		});
}

FViewTransform SSlateCanvasImpl::MakeViewTransform(const FGeometry& InGeometry) const
{
	return FViewTransform({
		.ViewBox  = GetViewBox(),
		.Viewport = Private::MakeViewport(InGeometry),
		.SizeMode = GetSizeMode(),
	});
}

FSlateToolContext SSlateCanvasImpl::MakeToolContext()
{
	return FSlateToolContext
		{
			.Canvas = *this,
			.ModifierKeys = FSlateApplication::Get().GetModifierKeys(),
		};
}

FSlateToolContext SSlateCanvasImpl::MakeToolContext(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FViewTransform ViewTransform = MakeViewTransform(InGeometry);
	const FVector2f LocalPoint = FVector2f(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
	const FVector2f LocalDelta = FVector2f(InGeometry.GetAccumulatedRenderTransform().Inverse().TransformVector(InMouseEvent.GetCursorDelta()));

	return FSlateToolContext
		{
			.Canvas = *this,
			.Point = ViewTransform.InverseTransformPoint(LocalPoint),
			.CanvasPoint = LocalPoint,
			.Delta = ViewTransform.InverseTransformVector(LocalDelta),
			.ModifierKeys = InMouseEvent.GetModifierKeys(),
		};
}

FSlateToolContext SSlateCanvasImpl::MakeStylusToolContext()
{
	FSlateToolContext Context = MakeToolContext();

	TArray<FVector2f> Points = StylusStroke.TakePoints(MakeViewTransform(GetPaintSpaceGeometry()));
	if (!Points.IsEmpty())
	{
		const FVector2f LastPoint = Points.Pop(EAllowShrinking::No);

		Context.Point = LastPoint;
		Context.CanvasPoint = MakeViewTransform(GetPaintSpaceGeometry()).TransformPoint(LastPoint);
		Context.IntermediatePoints = MoveTemp(Points);

		Context.Delta = LastStylusToolPoint.IsSet() ? LastPoint - *LastStylusToolPoint : FVector2f::ZeroVector;
		LastStylusToolPoint = LastPoint;
	}

	return Context;
}

FSlateToolPaintArgs SSlateCanvasImpl::MakeToolPaintArgs(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId) const
{
	const bool bPointerOnCanvas = IsHovered() || HasMouseCapture();

	return FSlateToolPaintArgs
		{
			.Canvas = *this,
			.AllottedGeometry = InAllottedGeometry,
			.DrawElements = OutDrawElements,
			.ViewTransform = MakeViewTransform(InAllottedGeometry),
			.CursorPosition = bPointerOnCanvas ? TOptional<FVector2f>(CursorPosition) : TOptional<FVector2f>(),
			.LayerId = InLayerId
		};
}

FSlateSceneDrawParams SSlateCanvasImpl::MakeDrawParams(const FGeometry& InGeometry, const FSlateRect& InCullingRect) const
{
	const FSlateRect LayoutRect  = InGeometry.GetLayoutBoundingRect();
	const FSlateRect ClippedRect = LayoutRect.IntersectionWith(InCullingRect);

	auto ToIntRect = [](const FSlateRect& InRect)
		{
			return FIntRect(
				FMath::TruncToInt(FMath::Max(0.f, InRect.Left)),
				FMath::TruncToInt(FMath::Max(0.f, InRect.Top)),
				FMath::TruncToInt(FMath::Max(0.f, InRect.Right)),
				FMath::TruncToInt(FMath::Max(0.f, InRect.Bottom)));
		};

	FSlateSceneDrawParams DrawParams;
	DrawParams.CanvasRect   = ToIntRect(LayoutRect);
	DrawParams.ClippingRect = ToIntRect(ClippedRect);
	DrawParams.Viewport     = Private::MakeViewport(InGeometry);
	DrawParams.SizeMode     = GetSizeMode();
	DrawParams.DPIScale     = InGeometry.Scale;

	DrawParams.SelectionOutlineColor = SelectionColor.Get(FStyleColors::Select.GetSpecifiedColor());
	DrawParams.SelectionOutlineThickness = 1;
	DrawParams.bDrawSelectionOutline = !bCinematicMode;
	return DrawParams;
}

void SSlateCanvasImpl::ResetPreviewScene()
{
	PreviewScene = FDoodleScene();
	PreviewScene.MarkDirty();
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
