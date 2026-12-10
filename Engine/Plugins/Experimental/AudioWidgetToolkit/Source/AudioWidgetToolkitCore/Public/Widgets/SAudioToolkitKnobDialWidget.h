// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Settings/AudioToolkitKnobWidgetSettings.h"
#include "Utils/AudioToolkitValueControlInputHelper.h"
#include "Widgets/SLeafWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	class IAudioToolkitProceduralFill;

	/**
	 * The knob's painted, interactive dial: body circle, indicator line, value arc, and all mouse
	 * handling, purely in normalized 0..1 travel space. A drag is always an anchored vertical drag
	 * (up increases); there is no jump-to-cursor. Raw input values are reported upward; the owning
	 * compound widget quantizes through its mapper and pushes the snapped value back. Value mapping,
	 * the label and the meaning of each event belong to the owning widget.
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
			// An unconsumed wheel passes on to the parent.
			SLATE_EVENT(FOnAudioToolkitValueControlWheel, OnWheel)

			// A Ctrl+click released before the cursor moved past the drag threshold; fired after OnDragFinished.
			SLATE_EVENT(FOnAudioToolkitValueControlResetRequested, OnResetRequested)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		// Pushes the owner's settings for display and hit math.
		UE_API void SetVisualSettings(const FAudioToolkitKnobWidgetSettingsSlate& InSettings);

		// Sets the displayed dial position (0..1). Display only; fires no events.
		UE_API void SetNormalizedValue(float InNormalizedValue);

		// Marks the dial as animated (one of its layer brushes is a material rather than a static texture), so the widget repaints continuously.
		UE_API void SetAnimatedFill(bool bInAnimatedFill);

		// Injects the procedural fill content, driven on a timer while FillMode is Procedural. Null disengages it.
		UE_API void SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill);

		// SWidget interface overrides
		UE_API virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
		UE_API virtual bool ComputeVolatility() const override;
		UE_API virtual FReply OnMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual FReply OnMouseMove(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual FReply OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual void OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent) override;
		UE_API virtual FReply OnMouseWheel(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual FCursorReply OnCursorQuery(const FGeometry& InMyGeometry, const FPointerEvent& InCursorEvent) const override;

		// Ring and body measurements derived from the allotted local size, and the arc's angles: the dial draws inside the
		// centered square, the ticks (when shown) take its outer band, the arc ring sits on the body's
		// clearance growing toward the knob edge inside that band, and the body sits inside it. An owner reads them to draw
		// over the dial in step with it.
		struct FDialGeometry
		{
			FVector2f Center = FVector2f::ZeroVector;
			float OuterRadius      = 0.0f;
			float KnobRadius       = 0.0f;
			float TrackOuterRadius = 0.0f;
			float InnerRadius      = 0.0f;
			float BodyRadius       = 0.0f;
			float ArcStartRadians  = 0.0f;
			float ArcSweepRadians  = 0.0f;
		};

		UE_API FDialGeometry ComputeDialGeometry(const FVector2f& InLocalSize) const;

	private:
		bool AreTicksVisible() const { return Settings.bShowTicks && Settings.NumTickIntervals > 0 && Settings.TickLength > 0.0f; }

		// The track ring paints (and its procedural fill runs) only when shown with a thickness and the body leaves room for it.
		bool IsTrackVisible() const { return KnobWidgetSettingsUtils::IsTrackVisible(Settings); }

		// True when the cursor is over the dial's circle (body, gap, and arc ring). Presses outside are
		// ignored so the widget's empty corners are not grabbable.
		UE_API bool IsCursorOverInteractiveArea(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const;

		// Procedural fill (EAudioWidgetToolkitFillMode::Procedural): the content is owned by the injected implementation; the widget only drives it on a timer.
		UE_API EActiveTimerReturnType UpdateProceduralTexture(double InCurrentTime, float InDeltaTime);
		UE_API bool ShouldRunProceduralTimer() const;
		UE_API void UpdateProceduralTimer();
		UE_API void StartProceduralTimer();
		UE_API void StopProceduralTimer();

		FAudioToolkitKnobWidgetSettingsSlate Settings;

		float NormalizedValue = 0.0f;

		// Anchored vertical-drag state (Ctrl fine 0.1x, Shift coarse 2x); every knob drag is relative.
		FAudioToolkitValueControlDragState DragState;

		// A Ctrl press that has not yet moved past the drag threshold; the dial reports no drag values while it is pending.
		FAudioToolkitValueControlResetClickState ResetClick;

		// Solid ring fill for the body outline, rebuilt from the outline color on each settings push.
		FAudioToolkitFillPainterSettingsSlate BodyOutlineFill;

		FOnAudioToolkitValueControlDragStarted OnDragStarted;
		FOnAudioToolkitValueControlDragged OnDragged;
		FOnAudioToolkitValueControlDragFinished OnDragFinished;
		FOnAudioToolkitValueControlWheel OnWheel;
		FOnAudioToolkitValueControlResetRequested OnResetRequested;

		TSharedPtr<IAudioToolkitProceduralFill> ProceduralFill;
		TSharedPtr<FActiveTimerHandle> ProceduralTimerHandle;
		mutable FIntPoint CachedPixelSize = FIntPoint::ZeroValue;

		// True when one of the dial's layer brushes is a material, which must repaint every frame to animate.
		bool bAnimatedFill = false;
	};
}

#undef UE_API
