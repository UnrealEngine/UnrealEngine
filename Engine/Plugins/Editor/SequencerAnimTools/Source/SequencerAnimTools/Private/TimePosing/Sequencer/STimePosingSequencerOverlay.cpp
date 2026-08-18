// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimePosing/Sequencer/STimePosingSequencerOverlay.h"

#include "AnimatedRange.h"
#include "Framework/Application/SlateApplication.h"
#include "ISequencer.h"
#include "Layout/Geometry.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "Math/Range.h"
#include "Misc/FrameRate.h"
#include "TimePosing/Sequencer/TimePosingSequencerExtension.h"
#include "TimePosing/TimePosingTool.h"

namespace UE::AIE::TimePosing
{
	void STimePosingSequencerOverlay::Construct(const FArguments& InArgs)
	{
		WeakSequencer = InArgs._WeakSequencer;
		SetVisibility(TAttribute<EVisibility>::CreateSP(this, &STimePosingSequencerOverlay::GetVisibilityFromExtension));
	}

	FTimePosingSequencerExtension* STimePosingSequencerOverlay::ResolveExtension() const
	{
		const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
		if (!Sequencer)
		{
			return nullptr;
		}
		const TSharedPtr<::UE::Sequencer::FSequencerEditorViewModel> ViewModel = Sequencer->GetViewModel();
		if (!ViewModel)
		{
			return nullptr;
		}
		return ViewModel->CastDynamic<FTimePosingSequencerExtension>();
	}

	FTimePosingTool* STimePosingSequencerOverlay::ResolveTool() const
	{
		if (FTimePosingSequencerExtension* Ext = ResolveExtension())
		{
			return &Ext->GetTool().Get();
		}
		return nullptr;
	}

	EVisibility STimePosingSequencerOverlay::GetVisibilityFromExtension() const
	{
		const FTimePosingSequencerExtension* Ext = ResolveExtension();
		if (!Ext || !Ext->IsActive())
		{
			return EVisibility::Collapsed;
		}
		// Only become hit-testable when the cursor is actually near an anchor (computed in Tick).
		// Off-anchor clicks must fall through so the SimpleView's underlying time slider widget
		// stays draggable. Currently-dragging is handled by mouse capture - once OnMouseButtonDown
		// fires and captures, Slate routes subsequent events to us regardless of visibility.
		return bCursorIsNearAnchor ? EVisibility::Visible : EVisibility::HitTestInvisible;
	}

	TFunction<double(FFrameNumber)> STimePosingSequencerOverlay::MakeFrameToLocalPixelX(const FGeometry& InGeometry) const
	{
		const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
		if (!Sequencer)
		{
			return TFunction<double(FFrameNumber)>();
		}

		const FAnimatedRange ViewRange = Sequencer->GetViewRange();
		const double InputMin = ViewRange.GetLowerBoundValue();
		const double InputMax = ViewRange.GetUpperBoundValue();
		const double Width = InGeometry.GetLocalSize().X;
		const double Span = FMath::Max(InputMax - InputMin, KINDA_SMALL_NUMBER);
		const double PixelsPerInput = Width / Span;
		const FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();

		return [InputMin, PixelsPerInput, TickResolution](FFrameNumber InFrame) -> double
		{
			const double Seconds = TickResolution.AsSeconds(FFrameTime(InFrame));
			return (Seconds - InputMin) * PixelsPerInput;
		};
	}

	FFrameNumber STimePosingSequencerOverlay::LocalPixelXToFrame(const FGeometry& InGeometry, double InLocalX) const
	{
		const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
		if (!Sequencer)
		{
			return FFrameNumber(0);
		}

		const FAnimatedRange ViewRange = Sequencer->GetViewRange();
		const double InputMin = ViewRange.GetLowerBoundValue();
		const double InputMax = ViewRange.GetUpperBoundValue();
		const double Width = InGeometry.GetLocalSize().X;
		const double Span = FMath::Max(InputMax - InputMin, KINDA_SMALL_NUMBER);
		const double PixelsPerInput = Width / Span;
		const double Seconds = InputMin + (PixelsPerInput > 0.0 ? (InLocalX / PixelsPerInput) : 0.0);
		return Sequencer->GetFocusedTickResolution().AsFrameNumber(Seconds);
	}

	void STimePosingSequencerOverlay::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		SLeafWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

		// Recompute "cursor over an anchor" every tick so the visibility attribute can flip between
		// HitTestInvisible (click-through to the underlying time slider) and Visible (catch the click
		// here for an anchor drag). One-tick lag is acceptable - the only race is a click landing in
		// the same frame the cursor crossed off an anchor, in which case our OnMouseButtonDown
		// re-hit-tests and returns Unhandled, dropping the click. Tighter than that would require a
		// per-pixel hit-test override that Slate doesn't natively expose.
		FTimePosingTool* Tool = ResolveTool();
		if (!Tool || !FSlateApplication::IsInitialized())
		{
			bCursorIsNearAnchor = false;
			return;
		}

		const FVector2D CursorScreenPos = FSlateApplication::Get().GetCursorPos();
		const FVector2D CursorLocalPos = AllottedGeometry.AbsoluteToLocal(CursorScreenPos);
		const FVector2D LocalSize = AllottedGeometry.GetLocalSize();

		if (CursorLocalPos.X < 0.0 || CursorLocalPos.X > LocalSize.X ||
			CursorLocalPos.Y < 0.0 || CursorLocalPos.Y > LocalSize.Y)
		{
			bCursorIsNearAnchor = false;
			return;
		}

		TFunction<double(FFrameNumber)> FrameToPixel = MakeFrameToLocalPixelX(AllottedGeometry);
		if (!FrameToPixel)
		{
			bCursorIsNearAnchor = false;
			return;
		}

		const TOptional<EAnchor> Hit = Tool->HitTest(
			CursorLocalPos.X, CursorLocalPos.Y, LocalSize.Y, FrameToPixel);
		bCursorIsNearAnchor = Hit.IsSet();
	}

	int32 STimePosingSequencerOverlay::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
	{
		const FTimePosingTool* Tool = ResolveTool();
		if (!Tool)
		{
			return LayerId;
		}

		TFunction<double(FFrameNumber)> FrameToPixel = MakeFrameToLocalPixelX(AllottedGeometry);
		if (!FrameToPixel)
		{
			return LayerId;
		}

		InteractionAdapter.Paint(
			AllottedGeometry,
			OutDrawElements,
			LayerId,
			bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect,
			FrameToPixel,
			Tool);

		return LayerId + 2; // anchor layer = LayerId + 1, return one above
	}

	FReply STimePosingSequencerOverlay::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		TFunction<double(FFrameNumber)> FrameToPixel = MakeFrameToLocalPixelX(MyGeometry);
		return InteractionAdapter.OnMouseButtonDown(*this, MyGeometry, MouseEvent, FrameToPixel, ResolveTool());
	}

	FReply STimePosingSequencerOverlay::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		TFunction<FFrameNumber(double)> PixelToFrame = [this, &MyGeometry](double InLocalX)
		{
			return LocalPixelXToFrame(MyGeometry, InLocalX);
		};
		return InteractionAdapter.OnMouseMove(*this, MyGeometry, MouseEvent, PixelToFrame, ResolveTool());
	}

	FReply STimePosingSequencerOverlay::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		return InteractionAdapter.OnMouseButtonUp(*this, MyGeometry, MouseEvent, ResolveTool());
	}

	void STimePosingSequencerOverlay::OnFocusLost(const FFocusEvent& InFocusEvent)
	{
		InteractionAdapter.OnFocusLost(InFocusEvent, ResolveTool());
	}
}
