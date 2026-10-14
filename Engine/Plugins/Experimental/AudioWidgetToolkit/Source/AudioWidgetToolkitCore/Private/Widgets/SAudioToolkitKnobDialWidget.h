// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Settings/AudioToolkitKnobWidgetSettings.h"
#include "Utils/AudioToolkitValueControlInputHelper.h"
#include "Widgets/SLeafWidget.h"

namespace UE::Audio::WidgetToolkit
{
	class IAudioToolkitProceduralFill;

	/**
	 * The knob's painted, interactive dial: body circle, indicator line, value arc, and all mouse
	 * handling, purely in normalized 0..1 travel space. A drag is always an anchored vertical drag
	 * (up increases); there is no jump-to-cursor. Raw input values are reported upward; the owning
	 * compound widget quantizes through its mapper and pushes the snapped value back. Mapping, label,
	 * and event policy do not live here.
	 */
	class SAudioToolkitKnobDialWidget : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitKnobDialWidget)
		{}
			// Mouse captured for a drag (left press on the interactive area).
			SLATE_EVENT(FOnAudioToolkitValueControlDragStarted, OnDragStarted)

			// Raw normalized value from a drag.
			SLATE_EVENT(FOnAudioToolkitValueControlDragged, OnDragged)

			// Mouse released after a captured drag.
			SLATE_EVENT(FOnAudioToolkitValueControlDragFinished, OnDragFinished)

			// Wheel notches; positive is wheel-up. The multiplier is the editor-standard modifier scale (Shift 10x, Ctrl 0.1x).
			SLATE_EVENT(FOnAudioToolkitValueControlWheel, OnWheel)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Pushes the owner's settings for display and hit math.
		void SetVisualSettings(const FAudioToolkitKnobWidgetSettingsSlate& InSettings);

		// Sets the displayed dial position (0..1). Display only; fires no events.
		void SetNormalizedValue(float InNormalizedValue);

		// Marks the dial as animated (one of its layer brushes is a material rather than a static texture), so the widget repaints continuously.
		void SetAnimatedFill(bool bInAnimatedFill);

		// Injects the procedural fill content, driven on a timer while FillMode is Procedural. Null disengages it.
		void SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill);

		// SWidget interface overrides
		virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
		virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
		virtual bool ComputeVolatility() const override;
		virtual FReply OnMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		virtual FReply OnMouseMove(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		virtual FReply OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		virtual void OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent) override;
		virtual FReply OnMouseWheel(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

	private:
		// Ring and body measurements derived from the allotted local size: the dial draws inside the
		// centered square, the arc ring sits on the body's clearance growing toward the dial edge, and
		// the body sits inside it.
		struct FDialGeometry
		{
			FVector2D Center;
			float OuterRadius      = 0.0f;
			float TrackOuterRadius = 0.0f;
			float InnerRadius      = 0.0f;
			float BodyRadius       = 0.0f;
		};

		FDialGeometry ComputeDialGeometry(const FVector2D& InLocalSize) const;

		// The track ring paints (and its procedural fill runs) only when shown with a thickness and the body leaves room for it.
		bool IsTrackVisible() const { return KnobWidgetSettingsUtils::IsTrackVisible(Settings); }

		// True when the cursor is over the dial's circle (body, gap, and arc ring). Presses outside are
		// ignored so the widget's empty corners are not grabbable.
		bool IsCursorOverInteractiveArea(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const;

		// Procedural fill (EAudioWidgetToolkitFillMode::Procedural): the content is owned by the injected implementation; the widget only drives it on a timer.
		EActiveTimerReturnType UpdateProceduralTexture(double InCurrentTime, float InDeltaTime);
		bool ShouldRunProceduralTimer() const;
		void UpdateProceduralTimer();
		void StartProceduralTimer();
		void StopProceduralTimer();

		FAudioToolkitKnobWidgetSettingsSlate Settings;

		float NormalizedValue = 0.0f;

		// Anchored vertical-drag state (Ctrl fine 0.1x, Shift coarse 2x); every knob drag is relative.
		FAudioToolkitValueControlDragState DragState;

		FOnAudioToolkitValueControlDragStarted OnDragStarted;
		FOnAudioToolkitValueControlDragged OnDragged;
		FOnAudioToolkitValueControlDragFinished OnDragFinished;
		FOnAudioToolkitValueControlWheel OnWheel;

		TSharedPtr<IAudioToolkitProceduralFill> ProceduralFill;
		TSharedPtr<FActiveTimerHandle> ProceduralTimerHandle;
		mutable FIntPoint CachedPixelSize = FIntPoint::ZeroValue;

		// True when one of the dial's layer brushes is a material, which must repaint every frame to animate.
		bool bAnimatedFill = false;
	};
}
