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
#include "Styling/SlateBrush.h"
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

FBox2f MakeSingleClickHitBox(const FGeometry& InGeometry, FVector2f InScreenPosition)
{
	constexpr float SingleClickHitRadius = 2.f;
	return FBox2f::BuildAABB(FVector2f(InGeometry.AbsoluteToLocal(InScreenPosition)), FVector2f(SingleClickHitRadius));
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
		CurrentTool.End();
	}
	CurrentTool = MoveTemp(InTool);
}

void SSlateCanvasImpl::SetToolSettings(FSlateToolSettings InSettings)
{
	ToolSettings = MoveTemp(InSettings);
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

	SelectedIds.Empty();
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

	if (SelectionMarquee.IsActive())
	{
		SelectionMarquee.Paint(InAllottedGeometry, OutDrawElements, ++InLayerId);
	}

	if (ShouldPaintCustomCursor())
	{
		PaintCustomCursor(InAllottedGeometry, OutDrawElements, ++InLayerId);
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
	// TODO: Deal with hard coded left mouse button to address touch
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	SelectionMarquee.End();

	if (CurrentTool.IsValid())
	{
		if (!CurrentTool.IsActive())
		{
			ResetPrimitives(PreviewScene);
			UpdatePreviewScene();

			ToolSettings.Desc.DrawOrder = ++CurrentDrawOrder;

			CurrentTool.Start(MakeToolContext(InGeometry, InMouseEvent), ToolSettings);

			return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
		}
	}
	else
	{
		return OnSelectionMouseButtonDown(InGeometry, InMouseEvent);
	}

	return FReply::Unhandled();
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

	UpdateCursorPosition(InGeometry, InMouseEvent);
	const bool bHasMouseCapture = HasMouseCaptureByUser(InMouseEvent.GetUserIndex(), InMouseEvent.GetPointerIndex());

	if (CurrentTool.IsValid())
	{
		if (CurrentTool.IsActive() && bHasMouseCapture)
		{
			UpdatePreviewScene();

			CurrentTool.Update(MakeToolContext(InGeometry, InMouseEvent));

			return FReply::Handled();
		}
	}
	else if (bHasMouseCapture)
	{
		return OnSelectionMouseMove(InGeometry, InMouseEvent);
	}

	return FReply::Unhandled();
}

FReply SSlateCanvasImpl::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	if (CurrentTool.IsValid())
	{
		if (CurrentTool.IsActive() && HasMouseCaptureByUser(InMouseEvent.GetUserIndex(), InMouseEvent.GetPointerIndex()))
		{
			CurrentTool.Commit(MakeToolContext(InGeometry, InMouseEvent));

			ModifyScene(LOCTEXT("DrawOnCanvas", "Draw on Canvas"),
				[This=this](FDoodleScene& InScene)
				{
					return AppendPrimitives(InScene, MoveTemp(This->PreviewScene));
				});

			ResetPreviewScene();
			CurrentTool.End();
		}

		EndMoveSelection();
		return FReply::Handled().ReleaseMouseCapture();
	}
	return OnSelectionMouseButtonUp(InGeometry, InMouseEvent);
}

void SSlateCanvasImpl::OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent)
{
	CurrentTool.End();
	EndMoveSelection();
	SelectionMarquee.End();
	ResetPrimitives(PreviewScene);
}

FCursorReply SSlateCanvasImpl::OnCursorQuery(const FGeometry& InGeometry, const FPointerEvent& InCursorEvent) const
{
	return ShouldPaintCustomCursor()
		? FCursorReply::Cursor(EMouseCursor::None)
		: FCursorReply::Cursor(EMouseCursor::Default);
}

SSlateCanvasImpl::ESelectionBehavior SSlateCanvasImpl::GetSelectionBehavior(const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.IsControlDown())
	{
		return ESelectionBehavior::Append;
	}

	if (InMouseEvent.IsAltDown())
	{
		return ESelectionBehavior::Remove;
	}

	return ESelectionBehavior::Set;
}

bool SSlateCanvasImpl::ShouldProcessMouseEvent(const FPointerEvent& InMouseEvent) const
{
	// Only process mouse events when no mouse has been captured,
	// or if the mouse has been captured that it matches the user and pointer index that captured it.
	return !HasMouseCapture() || HasMouseCaptureByUser(InMouseEvent.GetUserIndex(), InMouseEvent.GetPointerIndex());
}

void SSlateCanvasImpl::UpdateCursorPosition(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	CursorPosition = FVector2f(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
}

FReply SSlateCanvasImpl::OnSelectionMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	EndMoveSelection();
	UpdateCursorPosition(InGeometry, InMouseEvent);
	SelectionStartPosition = CursorPosition;

	const FBox2f HitBox = Private::MakeSingleClickHitBox(InGeometry, InMouseEvent.GetScreenSpacePosition());

	const FBox2f SelectionBox = Private::GeometryBoxToLocal(Instance.DrawParams, Instance.SelectionBoundingBox);
	const bool bOnSelection = SelectionBox.bIsValid && SelectionBox.Intersect(HitBox);
	if (!bOnSelection)
	{
		ModifySelection(HitBox, GetSelectionBehavior(InMouseEvent), ESelectionHitTest::Single);
	}

	bPendingMoveSelections = !SelectedIds.IsEmpty();
	return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
}

FReply SSlateCanvasImpl::OnSelectionMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (IsMovingSelection())
	{
		if (const FDoodleScene* const Scene = GetScene())
		{
			const FVector2f CursorDelta = InGeometry.GetAccumulatedRenderTransform().Inverse().TransformVector(InMouseEvent.GetCursorDelta());
			const FVector2f TransformedDelta = MakeViewTransform(InGeometry, *Scene).InverseTransformVector(CursorDelta);

			ModifyScene(LOCTEXT("MoveSelection","Move Selection"),
				[TransformedDelta, this](FDoodleScene& InScene)
				{
					// Offsets the scene transforms rather than the points, so the moved primitives keep the geometry they already built
					return OffsetPrimitives(InScene, SelectedIds, TransformedDelta);
				});
		}
	}
	else if (SelectionMarquee.IsActive())
	{
		SelectionMarquee.Update(CursorPosition);
	}
	else if (FVector2f::Distance(SelectionStartPosition, CursorPosition) > FSlateApplication::Get().GetDragTriggerDistance())
	{
		if (bPendingMoveSelections)
		{
			BeginMoveSelection();
			bPendingMoveSelections = false;
		}
		else
		{
			SelectionMarquee.Start(SelectionStartPosition);
			SelectionMarquee.Update(CursorPosition);
		}
	}
	return FReply::Handled();
}

FReply SSlateCanvasImpl::OnSelectionMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (IsMovingSelection())
	{
		EndMoveSelection();
	}
	else
	{
		FBox2f HitBox;
		const ESelectionHitTest HitTest = SelectionMarquee.IsActive()
			? ESelectionHitTest::Multi
			: ESelectionHitTest::Single;

		// Marquee selection
		if (SelectionMarquee.IsActive())
		{
			HitBox = SelectionMarquee.MakeBox();
			SelectionMarquee.End();
		}
		// Point selection
		else
		{
			HitBox = Private::MakeSingleClickHitBox(InGeometry, InMouseEvent.GetScreenSpacePosition());
		}

		ModifySelection(HitBox, GetSelectionBehavior(InMouseEvent), HitTest);
	}

	return FReply::Handled().ReleaseMouseCapture();
}

bool SSlateCanvasImpl::IsMovingSelection() const
{
	return bMovingSelections;
}

void SSlateCanvasImpl::BeginMoveSelection()
{
	if (!bMovingSelections)
	{
		bMovingSelections = true;
		OnBeginMoveSelection.ExecuteIfBound();
	}
	bPendingMoveSelections = false;
}

void SSlateCanvasImpl::EndMoveSelection()
{
	if (bMovingSelections)
	{
		bMovingSelections = false;
		OnEndMoveSelection.ExecuteIfBound();
	}
	bPendingMoveSelections = false;
}

void SSlateCanvasImpl::ModifySelection(FBox2f InSelectionHitBox, ESelectionBehavior InBehavior, ESelectionHitTest InHitTest)
{
	const FBox2f HitBox = Private::LocalBoxToGeometry(Instance.DrawParams, InSelectionHitBox);

	auto ForEachHitPrimitive = [&Instance=Instance, &HitBox, InHitTest](TFunctionRef<void(const FGuid&)> InFunc)
		{
			ForEachOverlappingPrimitive(*Instance.GeometryScene, Instance.GeometryPrimitives, HitBox,
				[&InFunc, InHitTest](const FGuid& InId)->bool
				{
					InFunc(InId);
					return InHitTest == ESelectionHitTest::Multi; // continue on multi selection, break immediately for single selection
				});
		};

	switch (InBehavior)
	{
	case ESelectionBehavior::Set:
		SelectedIds.Reset();
		// falls through

	case ESelectionBehavior::Append:
		ForEachHitPrimitive(
			[&SelectedIds=SelectedIds](const FGuid& InId)
			{
				SelectedIds.Add(InId);
			});
		break;

	case ESelectionBehavior::Remove:
		ForEachHitPrimitive(
			[&SelectedIds=SelectedIds](const FGuid& InId)
			{
				SelectedIds.Remove(InId);
			});
		break;
	}

	Private::UpdateSelectedPrimitives(Instance, SceneCanvasDrawer, SelectedIds);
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

void SSlateCanvasImpl::PaintCustomCursor(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId) const
{
	const FDoodleScene* const Scene = GetScene();
	if (!Scene)
	{
		return;
	}

	const FViewTransform ViewTransform = MakeViewTransform(InAllottedGeometry, *Scene);

	// Convert brush size from view box space to viewport space
	const FVector2f Radius = FVector2f(ViewTransform.TransformScalar(ToolSettings.BrushStyle.Size * 0.5f));
	if (Radius.X <= 0.f)
	{
		return;
	}

	FLinearColor BorderColor = FLinearColor::White;
	FLinearColor FillColor = ToolSettings.BrushStyle.Color;
	FillColor.A = 1.f;

	const bool bLightColor = FillColor.GetLuminance() > 0.5f;
	if (bLightColor)
	{
		BorderColor = FLinearColor(0.25f, 0.25f, 0.25f);
	}

	FSlateBrush CircleBrush;
	CircleBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	CircleBrush.TintColor = FLinearColor::Transparent;
	CircleBrush.OutlineSettings.Color = BorderColor;
	CircleBrush.OutlineSettings.Width = 2.f;
	CircleBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;

	FSlateDrawElement::MakeBox(OutDrawElements
		, InLayerId
		, InAllottedGeometry.ToPaintGeometry(2.f * Radius, FSlateLayoutTransform(1.f, CursorPosition - Radius))
		, &CircleBrush
		, ESlateDrawEffect::None
		, FillColor);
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

bool SSlateCanvasImpl::ShouldPaintCustomCursor() const
{
	return !bCinematicMode && CurrentTool.IsValid() && (IsHovered() || HasMouseCapture());
}

ESizeMode SSlateCanvasImpl::GetSizeMode() const
{
	return SizeMode.Get(ESizeMode::Stretch);
}

FViewTransform SSlateCanvasImpl::MakeViewTransform(const FGeometry& InGeometry, const FDoodleScene& InScene) const
{
	return FViewTransform({
		.ViewBox  = InScene.ViewBox,
		.Viewport = Private::MakeViewport(InGeometry),
		.SizeMode = GetSizeMode(),
	});
}

FVector2f SSlateCanvasImpl::GetViewBoxPoint(const FGeometry& InGeometry, FVector2d InScreenPosition) const
{
	const FVector2f ViewportPoint = FVector2f(InGeometry.AbsoluteToLocal(InScreenPosition));
	return MakeViewTransform(InGeometry, PreviewScene).InverseTransformPoint(ViewportPoint);
}

FSlateToolContext SSlateCanvasImpl::MakeToolContext(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FSlateToolContext {
		.SceneRef = PreviewScene,
		.Point = GetViewBoxPoint(InGeometry, InMouseEvent.GetScreenSpacePosition()),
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

const FDoodleScene* SSlateCanvasImpl::GetScene() const
{
	if (GetSceneDelegate.IsBound())
	{
		return GetSceneDelegate.Execute();
	}
	return nullptr;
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
