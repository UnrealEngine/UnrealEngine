// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitSliderBarWidget.h"

#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SAudioToolkitFillWidget.h"
#include "Widgets/SAudioToolkitRulerWidget.h"

namespace UE::Audio::WidgetToolkit
{
	namespace SAudioToolkitSliderBarWidgetPrivate
	{
		// A rect of the authored size clamped to the widget, centered in it.
		struct FCenteredRect
		{
			FVector2f Size;
			FVector2f Offset;
		};

		// Travel-axis start and length of a centered rect.
		struct FTravelSpan
		{
			float Start  = 0.0f;
			float Length = 0.0f;
		};

		// Authored sizes are for a vertical slider (X across, Y along the travel); horizontal transposes them.
		FVector2f OrientSize(const FVector2f& InSize, const bool bInVertical)
		{
			return bInVertical ? InSize : FVector2f(InSize.Y, InSize.X);
		}

		FCenteredRect MakeCenteredRect(const FVector2f& InLocalSize, const FVector2f& InAuthoredSize)
		{
			const FVector2f Size(FMath::Min(InAuthoredSize.X, InLocalSize.X), FMath::Min(InAuthoredSize.Y, InLocalSize.Y));

			return { Size, (InLocalSize - Size) * 0.5f };
		}

		FTravelSpan MakeTrackTravelSpan(const FVector2f& InLocalSize, const FVector2f& InTrackSize, const bool bInVertical)
		{
			const FCenteredRect Track = MakeCenteredRect(InLocalSize, InTrackSize);

			return bInVertical
				? FTravelSpan{ static_cast<float>(Track.Offset.Y), static_cast<float>(Track.Size.Y) }
				: FTravelSpan{ static_cast<float>(Track.Offset.X), static_cast<float>(Track.Size.X) };
		}

		bool IsInsideRect(const FCenteredRect& InRect, const FVector2f& InPosition)
		{
			return InPosition.X >= InRect.Offset.X && InPosition.X <= InRect.Offset.X + InRect.Size.X
				&& InPosition.Y >= InRect.Offset.Y && InPosition.Y <= InRect.Offset.Y + InRect.Size.Y;
		}
	}

	SAudioToolkitSliderBarWidget::SAudioToolkitSliderBarWidget()
		: Children(this)
	{
	}

	void SAudioToolkitSliderBarWidget::Construct(const FArguments& InArgs)
	{
		OnDragStarted    = InArgs._OnDragStarted;
		OnDragged        = InArgs._OnDragged;
		OnDragFinished   = InArgs._OnDragFinished;
		OnWheel          = InArgs._OnWheel;
		OnResetRequested = InArgs._OnResetRequested;

		// Fill layers, back to front; input stays on this widget, so the layers never take hits.
		BackplateFill = SNew(SAudioToolkitFillWidget)
			.Color(InArgs._BackplateColor)
			.Visibility(EVisibility::HitTestInvisible);

		TrackFill = SNew(SAudioToolkitFillWidget)
			.Color(InArgs._TrackBackgroundColor)
			.Visibility(EVisibility::HitTestInvisible);

		ValueFill = SNew(SAudioToolkitFillWidget)
			.Color(InArgs._FillColor)
			.Visibility(EVisibility::HitTestInvisible);

		Ruler = SNew(SAudioToolkitRulerWidget)
			.Settings(FAudioToolkitRulerSettings(false))
			.Visibility(EVisibility::HitTestInvisible);

		Children.Add(BackplateFill.ToSharedRef());
		Children.Add(TrackFill.ToSharedRef());
		Children.Add(ValueFill.ToSharedRef());
		Children.Add(Ruler.ToSharedRef());
	}

	void SAudioToolkitSliderBarWidget::SetVisualSettings(const FAudioToolkitSliderWidgetSettingsSlate& InSettings)
	{
		Settings = InSettings;

		// The corner radius clamps to half the smaller dimension (circle or capsule), matching the fill painter.
		HandleSolidBrush = FSlateRoundedBoxBrush(FLinearColor::White, FMath::Clamp(Settings.HandleCornerRadius, 0.0f, static_cast<float>(FMath::Min(Settings.HandleSize.X, Settings.HandleSize.Y)) * 0.5f));

		ValueFill->SetFillAmount(NormalizedValue);

		// A bound orientation can change on any frame, so Tick keeps the layers' constant orientations following it.
		UpdateFillOrientation();
		SetCanTick(Settings.Orientation.IsBound());

		BackplateFill->SetCornerRadius(Settings.BackplateCornerRadius);
		TrackFill->SetCornerRadius(Settings.TrackCornerRadius);
		ValueFill->SetCornerRadius(Settings.TrackCornerRadius);

		// The track is centered and its length scales with the bar (see ComputeScaledStripSize), so its share of the
		// travel length is fixed by the authored sizes; the ruler spans the full length and insets to the track's span.
		const double ReferenceLength = ComputeTravelReferenceLength();
		const float TrackInsetFraction = ReferenceLength > 0.0 ? static_cast<float>(0.5 * (1.0 - Settings.TrackSize.Y / ReferenceLength)) : 0.0f;

		Ruler->SetOrientation(Settings.Orientation);
		Ruler->SetTravelInsets(TrackInsetFraction, TrackInsetFraction);

		// Volatility included: a push can change which attributes are bound, which changes ComputeVolatility's result.
		Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint | EInvalidateWidgetReason::Volatility);
	}

	void SAudioToolkitSliderBarWidget::SetFillSettings(const FAudioToolkitFillPainterSettings& InBackplate, const FAudioToolkitFillPainterSettings& InTrackBackground, const FAudioToolkitFillPainterSettings& InFill)
	{
		BackplateFill->SetFillPainterSettings(InBackplate);
		TrackFill->SetFillPainterSettings(InTrackBackground);
		ValueFill->SetFillPainterSettings(InFill);

		// The backplate's visibility widens or narrows the interactive strip; the layers invalidate their own paint.
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SAudioToolkitSliderBarWidget::SetRulerSettings(const FAudioToolkitRulerSettings& InRulerSettings, const FText& InUnitsText)
	{
		RulerSide = InRulerSettings.Side;

		Ruler->SetSettings(InRulerSettings);
		Ruler->SetUnitsText(InUnitsText);

		// The ruler's side and cross size change this widget's desired size and arrangement.
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SAudioToolkitSliderBarWidget::SetRulerMapper(const FAudioToolkitValueMapper& InMapper)
	{
		Ruler->SetMapper(InMapper);
	}

	void SAudioToolkitSliderBarWidget::SetNormalizedValue(float InNormalizedValue)
	{
		NormalizedValue = FMath::Clamp(InNormalizedValue, 0.0f, 1.0f);

		// The handle center travels the track rect, so the fill amount is the value itself.
		ValueFill->SetFillAmount(NormalizedValue);

		// The handle is painted by this widget at the value position.
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SAudioToolkitSliderBarWidget::SetAnimatedFill(bool bInAnimatedFill)
	{
		BackplateFill->SetAnimatedFill(bInAnimatedFill);
		TrackFill->SetAnimatedFill(bInAnimatedFill);
		ValueFill->SetAnimatedFill(bInAnimatedFill);
	}

	void SAudioToolkitSliderBarWidget::SetAnimatedHandle(bool bInAnimatedHandle)
	{
		if (bAnimatedHandle == bInAnimatedHandle)
		{
			return;
		}

		// This widget paints the handle, so it carries the handle's volatility.
		bAnimatedHandle = bInAnimatedHandle;

		Invalidate(EInvalidateWidgetReason::PaintAndVolatility);
	}

	void SAudioToolkitSliderBarWidget::SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill)
	{
		ValueFill->SetProceduralFill(InProceduralFill);
	}

	FVector2D SAudioToolkitSliderBarWidget::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		using namespace SAudioToolkitSliderBarWidgetPrivate;

		// The desired size envelopes the authored DesiredSize and the strip rects, in the current orientation.
		const bool bVertical = (Settings.Orientation.Get() == Orient_Vertical);
		const FVector2f Desired = OrientSize(FVector2f(Settings.DesiredSize), bVertical);
		const FVector2f Backplate = OrientSize(FVector2f(Settings.BackplateSize), bVertical);
		const FVector2f Track = OrientSize(FVector2f(Settings.TrackSize), bVertical);

		FVector2f Size(
			FMath::Max3(Desired.X, Backplate.X, Track.X),
			FMath::Max3(Desired.Y, Backplate.Y, Track.Y));

		// The ruler sits beside the strips on one side; matching room on the other side keeps the strips centered.
		// Cross axis only: the travel length is the reference ComputeScaledStripSize scales from.
		const FVector2f RulerSize = Ruler->GetDesiredSize();
		const double BodyCross = ComputeBodyCrossSize(bVertical);

		if (bVertical)
		{
			Size.X = FMath::Max(Size.X, static_cast<float>(BodyCross + 2.0 * RulerSize.X));
		}
		else
		{
			Size.Y = FMath::Max(Size.Y, static_cast<float>(BodyCross + 2.0 * RulerSize.Y));
		}

		return FVector2D(Size);
	}

	double SAudioToolkitSliderBarWidget::ComputeBodyCrossSize(bool bInVertical) const
	{
		// Authored strip sizes are vertical (X across the travel); the handle size is not transposed.
		const double HandleCross = bInVertical ? Settings.HandleSize.X : Settings.HandleSize.Y;

		return FMath::Max3(Settings.BackplateSize.X, Settings.TrackSize.X, HandleCross);
	}

	FVector2f SAudioToolkitSliderBarWidget::ComputeScaledStripSize(const FVector2f& InAuthoredSize, const FVector2f& InLocalSize) const
	{
		using namespace SAudioToolkitSliderBarWidgetPrivate;

		// The travel-axis length scales with the widget from the reference length; the cross size stays authored
		// (MakeCenteredRect clamps it when the widget is narrower).
		const double ReferenceLength = ComputeTravelReferenceLength();
		const bool bVertical = (Settings.Orientation.Get() == Orient_Vertical);
		const FVector2f OrientedSize = OrientSize(InAuthoredSize, bVertical);

		if (bVertical)
		{
			const double Scale = ReferenceLength > 0.0 ? InLocalSize.Y / ReferenceLength : 1.0;

			return FVector2f(OrientedSize.X, OrientedSize.Y * Scale);
		}

		const double Scale = ReferenceLength > 0.0 ? InLocalSize.X / ReferenceLength : 1.0;

		return FVector2f(OrientedSize.X * Scale, OrientedSize.Y);
	}

	double SAudioToolkitSliderBarWidget::ComputeTravelReferenceLength() const
	{
		// Authored sizes are vertical, so Y is the travel axis in either orientation.
		return FMath::Max3(Settings.DesiredSize.Y, Settings.BackplateSize.Y, Settings.TrackSize.Y);
	}

	FChildren* SAudioToolkitSliderBarWidget::GetChildren()
	{
		return &Children;
	}

	bool SAudioToolkitSliderBarWidget::ComputeVolatility() const
	{
		return SPanel::ComputeVolatility()
			|| Settings.HandleColor.IsBound()
			|| Settings.Orientation.IsBound()
			|| bAnimatedHandle;
	}

	void SAudioToolkitSliderBarWidget::Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		UpdateFillOrientation();
	}

	void SAudioToolkitSliderBarWidget::UpdateFillOrientation()
	{
		const EOrientation Orientation = Settings.Orientation.Get();

		BackplateFill->SetFillOrientation(Orientation);
		TrackFill->SetFillOrientation(Orientation);
		ValueFill->SetFillOrientation(Orientation);
	}

	void SAudioToolkitSliderBarWidget::OnArrangeChildren(const FGeometry& InAllottedGeometry, FArrangedChildren& OutArrangedChildren) const
	{
		using namespace SAudioToolkitSliderBarWidgetPrivate;

		const FVector2f LocalSize = InAllottedGeometry.GetLocalSize();

		// Centered rects: authored cross sizes, travel lengths scaled with the widget.
		const FCenteredRect Backplate = MakeCenteredRect(LocalSize, ComputeScaledStripSize(FVector2f(Settings.BackplateSize), LocalSize));
		const FCenteredRect Track = MakeCenteredRect(LocalSize, ComputeScaledStripSize(FVector2f(Settings.TrackSize), LocalSize));

		const auto ArrangeStrip = [&InAllottedGeometry, &OutArrangedChildren](const TSharedPtr<SAudioToolkitFillWidget>& InLayer, const FCenteredRect& InRect)
		{
			if (OutArrangedChildren.Accepts(InLayer->GetVisibility()))
			{
				OutArrangedChildren.AddWidget(InAllottedGeometry.MakeChild(InLayer.ToSharedRef(), InRect.Size, FSlateLayoutTransform(InRect.Offset)));
			}
		};

		ArrangeStrip(BackplateFill, Backplate);
		ArrangeStrip(TrackFill, Track);
		ArrangeStrip(ValueFill, Track);

		// Ruler beside the centered body on its side, spanning the full travel length.
		if (OutArrangedChildren.Accepts(Ruler->GetVisibility()))
		{
			const bool bVertical = (Settings.Orientation.Get() == Orient_Vertical);
			const FVector2f RulerDesiredSize = Ruler->GetDesiredSize();
			const double LocalCross = bVertical ? LocalSize.X : LocalSize.Y;
			const double RulerCross = FMath::Min(static_cast<double>(bVertical ? RulerDesiredSize.X : RulerDesiredSize.Y), LocalCross);
			const double BodyCross  = FMath::Min(ComputeBodyCrossSize(bVertical), LocalCross);
			const double BodyStart  = 0.5 * (LocalCross - BodyCross);

			// Clamped inside the widget: with less cross space than desired, the ruler overlaps the strips rather than overflowing.
			const double RulerStart = FMath::Clamp(RulerSide == EAudioToolkitRulerSide::LeftOrTop ? BodyStart - RulerCross : BodyStart + BodyCross, 0.0, LocalCross - RulerCross);

			const FVector2f RulerRectSize = bVertical ? FVector2f(static_cast<float>(RulerCross), LocalSize.Y) : FVector2f(LocalSize.X, static_cast<float>(RulerCross));
			const FVector2f RulerOffset   = bVertical ? FVector2f(static_cast<float>(RulerStart), 0.0f) : FVector2f(0.0f, static_cast<float>(RulerStart));

			OutArrangedChildren.AddWidget(InAllottedGeometry.MakeChild(Ruler.ToSharedRef(), RulerRectSize, FSlateLayoutTransform(RulerOffset)));
		}
	}

	int32 SAudioToolkitSliderBarWidget::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
	{
		const FVector2f LocalSize = InAllottedGeometry.GetLocalSize();
		const bool bVertical = (Settings.Orientation.Get() == Orient_Vertical);

		// Fill layers and ruler, each on its own layer: SPanel paints all children on one layer, where Slate's batching
		// does not keep their order (a square track's box can draw under a rounded backplate's gradient).
		FArrangedChildren ArrangedChildren(EVisibility::Visible);
		ArrangeChildren(InAllottedGeometry, ArrangedChildren);

		const FPaintArgs ChildArgs = InArgs.WithNewParent(this);
		const bool bChildrenEnabled = ShouldBeEnabled(bInParentEnabled);
		int32 LayerId = InLayerId;

		for (int32 ChildIndex = 0; ChildIndex < ArrangedChildren.Num(); ++ChildIndex)
		{
			const FArrangedWidget& Child = ArrangedChildren[ChildIndex];

			if (!IsChildWidgetCulled(InCullingRect, Child))
			{
				LayerId = Child.Widget->Paint(ChildArgs, Child.Geometry, InCullingRect, OutDrawElements, LayerId + 1, InWidgetStyle, bChildrenEnabled);
			}
		}

		++LayerId;

		// Handle (centered on the value along the travel axis)
		const FVector2f ClampedHandleSize = ComputeClampedHandleSize(LocalSize);
		const FVector2f HandleOffset      = ComputeHandleOffset(LocalSize, bVertical);

		const FPaintGeometry HandleGeometry = InAllottedGeometry.ToPaintGeometry(ClampedHandleSize, FSlateLayoutTransform(HandleOffset));

		const bool bHandleBrushValid = Settings.HandleBrush.GetResourceObject() || Settings.HandleBrush.GetResourceName() != NAME_None;
		const FLinearColor WidgetStyleTint = InWidgetStyle.GetColorAndOpacityTint();
		const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bInParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;

		if (Settings.HandleShape == EAudioWidgetToolkitHandleShape::Brush && bHandleBrushValid)
		{
			// The draw element does not apply the brush's authored tint itself; pass it explicitly.
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				HandleGeometry,
				&Settings.HandleBrush,
				DrawEffects,
				WidgetStyleTint * Settings.HandleBrush.GetTint(InWidgetStyle));
		}
		else
		{
			// Solid, and the fallback for a Brush shape with no resource assigned.
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				HandleGeometry,
				&HandleSolidBrush,
				DrawEffects,
				WidgetStyleTint * Settings.HandleColor.Get());
		}

		return LayerId;
	}

	float SAudioToolkitSliderBarWidget::ComputeHandleCenter(const FVector2f& InLocalSize, bool bInVertical) const
	{
		using namespace SAudioToolkitSliderBarWidgetPrivate;

		// The handle center travels the track rect; at the extremes the handle overhangs the track's caps.
		const float Value = FMath::Clamp(NormalizedValue, 0.0f, 1.0f);
		const FTravelSpan Track = MakeTrackTravelSpan(InLocalSize, ComputeScaledStripSize(FVector2f(Settings.TrackSize), InLocalSize), bInVertical);

		return Track.Start + Track.Length * (bInVertical ? (1.0f - Value) : Value);
	}

	FVector2f SAudioToolkitSliderBarWidget::ComputeHandleOffset(const FVector2f& InLocalSize, bool bInVertical) const
	{
		const FVector2f ClampedHandleSize = ComputeClampedHandleSize(InLocalSize);
		const float HandleCenter = ComputeHandleCenter(InLocalSize, bInVertical);

		// Centered on the value along the travel axis, clamped so the handle never leaves the widget; centered across.
		if (bInVertical)
		{
			return FVector2f((InLocalSize.X - ClampedHandleSize.X) * 0.5f, FMath::Clamp(HandleCenter - ClampedHandleSize.Y * 0.5f, 0.0f, InLocalSize.Y - ClampedHandleSize.Y));
		}

		return FVector2f(FMath::Clamp(HandleCenter - ClampedHandleSize.X * 0.5f, 0.0f, InLocalSize.X - ClampedHandleSize.X), (InLocalSize.Y - ClampedHandleSize.Y) * 0.5f);
	}

	FVector2f SAudioToolkitSliderBarWidget::ComputeClampedHandleSize(const FVector2f& InLocalSize) const
	{
		const FVector2f HandleSize(Settings.HandleSize);

		return FVector2f(FMath::Min(HandleSize.X, InLocalSize.X), FMath::Min(HandleSize.Y, InLocalSize.Y));
	}

	bool SAudioToolkitSliderBarWidget::IsCursorOverInteractiveArea(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const
	{
		using namespace SAudioToolkitSliderBarWidgetPrivate;

		const FVector2f LocalPosition = InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
		const FVector2f LocalSize = InMyGeometry.GetLocalSize();

		const bool bVertical = (Settings.Orientation.Get() == Orient_Vertical);

		// Track rect, and its backplate rect when visible.
		if (IsInsideRect(MakeCenteredRect(LocalSize, ComputeScaledStripSize(FVector2f(Settings.TrackSize), LocalSize)), LocalPosition))
		{
			return true;
		}

		if (BackplateFill->IsShowingFill() && IsInsideRect(MakeCenteredRect(LocalSize, ComputeScaledStripSize(FVector2f(Settings.BackplateSize), LocalSize)), LocalPosition))
		{
			return true;
		}

		// The handle's own rect, which can be wider than the strip.
		return IsInsideRect(FCenteredRect{ ComputeClampedHandleSize(LocalSize), ComputeHandleOffset(LocalSize, bVertical) }, LocalPosition);
	}

	float SAudioToolkitSliderBarWidget::ComputeNormalizedValueFromCursor(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const
	{
		using namespace SAudioToolkitSliderBarWidgetPrivate;

		const FVector2f LocalPosition = InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());

		const bool bVertical = (Settings.Orientation.Get() == Orient_Vertical);

		// The handle center travels the track rect (see ComputeHandleCenter), so map the cursor over that
		// same span to keep the handle centered under the cursor.
		const FVector2f LocalSize = InMyGeometry.GetLocalSize();
		const FTravelSpan Track   = MakeTrackTravelSpan(LocalSize, ComputeScaledStripSize(FVector2f(Settings.TrackSize), LocalSize), bVertical);

		// A zero-length track leaves the handle nowhere to move, so a press or plain drag keeps the current value.
		if (Track.Length <= 0.0f)
		{
			return NormalizedValue;
		}

		const float AlongPosition = static_cast<float>(bVertical ? LocalPosition.Y : LocalPosition.X);
		const float NewValue = (AlongPosition - Track.Start) / Track.Length;

		return FMath::Clamp(bVertical ? 1.0f - NewValue : NewValue, 0.0f, 1.0f);
	}

	FReply SAudioToolkitSliderBarWidget::OnMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		using namespace ValueControlInput;

		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && IsCursorOverInteractiveArea(InMyGeometry, InMouseEvent))
		{
			OnDragStarted.ExecuteIfBound();

			const float DragMultiplier = GetInputEventMultiplier(InMouseEvent, ShiftDragMultiplier);
			bAnchoredDrag = DragMultiplier != 1.0f;

			if (bAnchoredDrag)
			{
				// A modifier drag (Ctrl fine, Shift coarse) anchors at the current value and never jumps to the cursor.
				ModifierDragState.Anchor(DragMultiplier, NormalizedValue, InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
			}
			else
			{
				ModifierDragState.Multiplier = 1.0f;

				OnDragged.ExecuteIfBound(ComputeNormalizedValueFromCursor(InMyGeometry, InMouseEvent));
			}

			// Ctrl always anchors above, so a pending reset click starts without moving the value.
			ResetClick.HandlePress(InMouseEvent);

			return FReply::Handled().CaptureMouse(SharedThis(this));
		}

		return FReply::Unhandled();
	}

	FReply SAudioToolkitSliderBarWidget::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		// Slate routes a quick second press only as a double click, so treat it as a press to let the drag start.
		return OnMouseButtonDown(InMyGeometry, InMouseEvent);
	}

	FReply SAudioToolkitSliderBarWidget::OnMouseMove(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		using namespace SAudioToolkitSliderBarWidgetPrivate;
		using namespace ValueControlInput;

		if (!HasMouseCapture())
		{
			return FReply::Unhandled();
		}

		// Re-anchor whenever the modifier state changes mid-drag, so switching modes never jumps the handle;
		// once anchored, the drag stays anchored (a mid-drag modifier release keeps relative 1x adjustment).
		const float DragMultiplier = GetInputEventMultiplier(InMouseEvent, ShiftDragMultiplier);

		// A pending reset click reports nothing; once it moves past the drag threshold it re-anchors here (it is
		// already an anchored drag), so the threshold travel never jumps the handle.
		if (ResetClick.IsPending())
		{
			if (!ResetClick.EndIfTravelled(InMouseEvent.GetScreenSpacePosition(), FSlateApplication::Get().GetDragTriggerDistance()))
			{
				return FReply::Handled();
			}

			ModifierDragState.Anchor(DragMultiplier, NormalizedValue, InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
		}
		else if (DragMultiplier != ModifierDragState.Multiplier)
		{
			ModifierDragState.Anchor(DragMultiplier, NormalizedValue, InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));

			bAnchoredDrag |= DragMultiplier != 1.0f;
		}

		if (bAnchoredDrag)
		{
			const FVector2f LocalPosition = InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
			const FVector2f LocalSize     = InMyGeometry.GetLocalSize();

			const bool bVertical = (Settings.Orientation.Get() == Orient_Vertical);

			const float Travel = FMath::Max(MakeTrackTravelSpan(LocalSize, ComputeScaledStripSize(FVector2f(Settings.TrackSize), LocalSize), bVertical).Length, 1.0f);
			const float CursorDelta = static_cast<float>(bVertical ? (ModifierDragState.AnchorPosition.Y - LocalPosition.Y) : (LocalPosition.X - ModifierDragState.AnchorPosition.X));

			OnDragged.ExecuteIfBound(ModifierDragState.ComputeDraggedValue(CursorDelta, Travel));
		}
		else
		{
			OnDragged.ExecuteIfBound(ComputeNormalizedValueFromCursor(InMyGeometry, InMouseEvent));
		}

		return FReply::Handled();
	}

	FReply SAudioToolkitSliderBarWidget::OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
		{
			// The drag finishes in OnMouseCaptureLost, reached through the capture release below, so a
			// capture stolen mid-drag (window deactivation, a modal) commits the same way as a mouse up.
			ResetClick.MarkReleased();

			return FReply::Handled().ReleaseMouseCapture();
		}

		return FReply::Unhandled();
	}

	void SAudioToolkitSliderBarWidget::OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent)
	{
		// The reset follows the drag's finish, so the owner sees a closed gesture before the value jumps.
		const bool bResetClick = ResetClick.ConsumeReset();

		OnDragFinished.ExecuteIfBound();

		if (bResetClick)
		{
			OnResetRequested.ExecuteIfBound();
		}

		SPanel::OnMouseCaptureLost(InCaptureLostEvent);
	}

	FReply SAudioToolkitSliderBarWidget::OnMouseWheel(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		using namespace ValueControlInput;

		// Gated like a press: the widget's empty margins pass the wheel through (e.g. to a parent scroll box).
		if (!IsCursorOverInteractiveArea(InMyGeometry, InMouseEvent))
		{
			return FReply::Unhandled();
		}

		const bool bConsumed = OnWheel.IsBound() && OnWheel.Execute(InMouseEvent.GetWheelDelta(), GetInputEventMultiplier(InMouseEvent, ShiftWheelMultiplier));

		return bConsumed ? FReply::Handled() : FReply::Unhandled();
	}
}
