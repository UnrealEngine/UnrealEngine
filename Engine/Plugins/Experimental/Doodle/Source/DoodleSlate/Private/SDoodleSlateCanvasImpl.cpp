// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDoodleSlateCanvasImpl.h"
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
void UpdateSelectedPrimitives(FSlateSceneInstance& Instance, TWeakPtr<FSlateCanvasDrawer> InCanvasDrawerWeak, const TSet<FGuid>& InSelectedIds)
{
	if (!InCanvasDrawerWeak.IsValid())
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
		[CanvasDrawerWeak=MoveTemp(InCanvasDrawerWeak), SelectedPrimitives=MoveTemp(SelectedPrimitives)](FRHICommandListImmediate& RHICmdList) mutable
		{
			if (TSharedPtr<FSlateCanvasDrawer> Drawer = CanvasDrawerWeak.Pin())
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
			.ViewBox = InSourceScene.ViewBox,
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

/** Paints the selection box for the given scene instance */
void PaintSelectionBox(const FSlateSceneInstance& InInstance, const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId)
{
	// Ensure that the box also considers the outline thickness of the selections so that these don't leak out.
	const FBox2f Box = GeometryBoxToLocal(InInstance.DrawParams, InInstance.SelectionBoundingBox)
		.ExpandBy(static_cast<float>(InInstance.DrawParams.SelectionOutlineThickness + 1));

	const FSlateBorderBrush SelectionBrush(NAME_None, FMargin(2.f));

	FSlateDrawElement::MakeBox(OutDrawElements
		, InLayerId
		, InAllottedGeometry.ToPaintGeometry(Box.GetSize(), FSlateLayoutTransform(1.f, Box.Min))
		, &SelectionBrush
		, ESlateDrawEffect::None
		, InInstance.DrawParams.SelectionOutlineColor);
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
	// Keep canvas drawers alive until all the pending render commands have been processed
	ENQUEUE_RENDER_COMMAND(DoodleSlateCanvasDrawerRelease)(
		[Drawer=MoveTemp(Instance.CanvasDrawer), PreviewDrawer=MoveTemp(PreviewInstance.CanvasDrawer)](FRHICommandListImmediate& RHICmdList) mutable
		{
			Drawer.Reset();
			PreviewDrawer.Reset();
		});
}

void SSlateCanvasImpl::Construct(const FArguments& InArgs)
{
	const TSharedRef<FSlateCanvasDrawer> CanvasDrawer = MakeShared<FSlateCanvasDrawer>();
	Instance.CanvasDrawer = CanvasDrawer;
	SceneCanvasDrawer = CanvasDrawer;

	PreviewInstance.CanvasDrawer = MakeShared<FSlatePreviewCanvasDrawer>();

	GetSceneDelegate     = InArgs._GetScene;
	OnModifyScene        = InArgs._OnModifyScene;
	OnBeginMoveSelection = InArgs._OnBeginMoveSelection;
	OnEndMoveSelection   = InArgs._OnEndMoveSelection;
	DesiredSize          = InArgs._DesiredSize;
	SizeMode             = InArgs._SizeMode;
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

	ModifyScene(LOCTEXT("RemoveSelected", "Remove Selected"),
		[&SelectedIds=SelectedIds](FDoodleScene& InScene)
		{
			return RemovePrimitives(InScene, SelectedIds);
		});

	SetSelectedPrimitives(TSet<FGuid>());
}

void SSlateCanvasImpl::ResetDrawOrder()
{
	CurrentDrawOrder = 0;

	if (GetSceneDelegate.IsBound())
	{
		const FDoodleScene* Scene = GetSceneDelegate.Execute();
		if (Scene && GetPrimitiveCount(*Scene) > 0)
		{
			ForEachPrimitiveDescs(*Scene,
				[&CurrentDrawOrder=CurrentDrawOrder](const FDoodlePrimitiveDescs& InDescs)
				{
					for (uint32 DrawOrder : InDescs.GetDrawOrders())
					{
						CurrentDrawOrder = FMath::Max(CurrentDrawOrder, DrawOrder);
					}
				});
		}
	}
}

const FDoodleScene* SSlateCanvasImpl::GetScene() const
{
	if (GetSceneDelegate.IsBound())
	{
		return GetSceneDelegate.Execute();
	}
	return nullptr;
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

void SSlateCanvasImpl::ModifyScene(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc)
{
	if (OnModifyScene.IsBound())
	{
		OnModifyScene.Execute(InDescription,
			[This=this, &InFunc](FDoodleScene& InScene)
			{
				ensure(&InScene == This->GetScene());
				return InFunc(InScene);
			});
	}
}

const TSet<FGuid>& SSlateCanvasImpl::GetSelectedPrimitives() const
{
	return SelectedIds;
}

void SSlateCanvasImpl::SetSelectedPrimitives(TSet<FGuid> InPrimitiveIds)
{
	SelectedIds = MoveTemp(InPrimitiveIds);
	Private::UpdateSelectedPrimitives(Instance, SceneCanvasDrawer, SelectedIds);
}

FBox2f SSlateCanvasImpl::GetSelectionBox() const
{
	return Private::GeometryBoxToLocal(Instance.DrawParams, Instance.SelectionBoundingBox);
}

void SSlateCanvasImpl::ForEachPrimitiveOverlapping(const FBox2f& InLocalBox, TFunctionRef<bool(const FGuid&)> InFunc) const
{
	ForEachOverlappingPrimitive(*Instance.GeometryScene
		, Instance.GeometryPrimitives
		, Private::LocalBoxToGeometry(Instance.DrawParams, InLocalBox)
		, InFunc);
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

	const FDoodleScene* Scene = GetScene();

	if (Scene)
	{
		FGeometryOptions GeometryOptions;
		if (Private::PaintSceneInstance(OutDrawElements, Instance, *Scene, DrawParams, GeometryOptions, ++InLayerId))
		{
			// The selection indexes into the geometry scene, so it only stays valid for the one it was taken against
			Private::UpdateSelectedPrimitives(Instance, SceneCanvasDrawer, SelectedIds);
		}
	}

	// Paint selection box if valid
	if (Instance.DrawParams.bDrawSelectionOutline && Instance.SelectionBoundingBox.bIsValid)
	{
		Private::PaintSelectionBox(Instance, InAllottedGeometry, OutDrawElements, ++InLayerId);
	}

	if (CurrentTool.IsActive())
	{
		FGeometryOptions GeometryOptions;
		GeometryOptions.bPreview = true;
		Private::PaintSceneInstance(OutDrawElements, PreviewInstance, PreviewScene, DrawParams, GeometryOptions, ++InLayerId);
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

	if (const FDoodleScene* Scene = GetScene())
	{
		return FVector2D(Scene->ViewBox.Size);
	}

	return FVector2D::ZeroVector;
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
	UpdatePreviewScene();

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

	UpdatePreviewScene();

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
		ModifyScene(LOCTEXT("DrawOnCanvas", "Draw on Canvas"),
			[This=this](FDoodleScene& InScene)
			{
				return AppendPrimitives(InScene, MoveTemp(This->PreviewScene));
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
	UpdatePreviewScene();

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
		UpdatePreviewScene();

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
		UpdatePreviewScene();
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

FViewTransform SSlateCanvasImpl::MakeViewTransform(const FGeometry& InGeometry) const
{
	// The preview scene tracks the source's view box, so it stands in while the canvas has no scene to draw
	const FDoodleScene* const Scene = GetScene();

	return FViewTransform({
		.ViewBox  = Scene ? Scene->ViewBox : PreviewScene.ViewBox,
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
	UpdatePreviewScene();
	PreviewScene.MarkDirty();
}

void SSlateCanvasImpl::UpdatePreviewScene()
{
	// Ensure the preview scene view box is up to date with current view box
	if (const FDoodleScene* const Scene = GetScene())
	{
		PreviewScene.ViewBox = Scene->ViewBox;
	}
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
