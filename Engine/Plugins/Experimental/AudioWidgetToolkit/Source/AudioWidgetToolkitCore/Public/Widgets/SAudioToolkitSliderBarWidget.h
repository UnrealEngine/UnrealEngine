// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Internationalization/Text.h"
#include "Layout/Children.h"
#include "Settings/AudioToolkitRulerSettings.h"
#include "Settings/AudioToolkitSliderWidgetSettings.h"
#include "Utils/AudioToolkitValueControlInputHelper.h"
#include "Widgets/SPanel.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	class FAudioToolkitValueMapper;
	class IAudioToolkitProceduralFill;
	class SAudioToolkitFillWidget;
	class SAudioToolkitRulerWidget;

	/**
	 * The slider's interactive bar: backplate, track, and value fill layers composed as fill widgets, a
	 * custom-painted handle, and all mouse handling, purely in normalized 0..1 travel space. Raw input
	 * positions are reported upward; the owning compound widget quantizes through its mapper and pushes
	 * the snapped position back. Value mapping, the label and the meaning of each event belong to the
	 * owning widget.
	 */
	class SAudioToolkitSliderBarWidget : public SPanel
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitSliderBarWidget)
		{}
			// Style: bindable per-layer colors; a bound color survives later settings pushes.
			SLATE_ATTRIBUTE(FLinearColor, BackplateColor)
			SLATE_ATTRIBUTE(FLinearColor, TrackBackgroundColor)
			SLATE_ATTRIBUTE(FLinearColor, FillColor)

			// Mouse captured for a drag (left press on the interactive area).
			SLATE_EVENT(FOnAudioToolkitValueControlDragStarted, OnDragStarted)

			// Raw normalized position from a click or drag.
			SLATE_EVENT(FOnAudioToolkitValueControlDragged, OnDragged)

			// Mouse released after a captured drag.
			SLATE_EVENT(FOnAudioToolkitValueControlDragFinished, OnDragFinished)

			// Wheel notches; positive is wheel-up. The multiplier is the editor-standard modifier scale (Shift 10x, Ctrl 0.1x).
			// An unconsumed wheel passes on to the parent.
			SLATE_EVENT(FOnAudioToolkitValueControlWheel, OnWheel)

			// A Ctrl+click released before the cursor moved past the drag threshold; fired after OnDragFinished.
			SLATE_EVENT(FOnAudioToolkitValueControlResetRequested, OnResetRequested)
		SLATE_END_ARGS()

		UE_API SAudioToolkitSliderBarWidget();

		UE_API void Construct(const FArguments& InArgs);

		// Pushes the owner's settings for layout and hit math. Rebuilds the rounded-box brushes.
		UE_API void SetVisualSettings(const FAudioToolkitSliderWidgetSettingsSlate& InSettings);

		// Pushes the three fill layers' settings into the composed fill widgets.
		UE_API void SetFillSettings(const FAudioToolkitFillPainterSettings& InBackplate, const FAudioToolkitFillPainterSettings& InTrackBackground, const FAudioToolkitFillPainterSettings& InFill);

		// Pushes the ruler's settings and the units its labels can repeat.
		UE_API void SetRulerSettings(const FAudioToolkitRulerSettings& InRulerSettings, const FText& InUnitsText);

		// Pushes the owner's mapper into the ruler, so its hashes follow the value mapping.
		UE_API void SetRulerMapper(const FAudioToolkitValueMapper& InMapper);

		// Sets the displayed handle position (0..1). Display only; fires no events.
		UE_API void SetNormalizedValue(float InNormalizedValue);

		// Marks the fill layers' brushes as animated (a material rather than a static texture), so the layers repaint continuously.
		UE_API void SetAnimatedFill(bool bInAnimatedFill);

		// Marks the handle brush as animated, so this widget repaints continuously; the fill layers are marked through SetAnimatedFill.
		UE_API void SetAnimatedHandle(bool bInAnimatedHandle);

		// Injects the value fill's procedural content, driven while FillMode is Procedural. Null disengages it.
		UE_API void SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill);

		// SWidget interface overrides
		UE_API virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
		UE_API virtual void OnArrangeChildren(const FGeometry& InAllottedGeometry, FArrangedChildren& OutArrangedChildren) const override;
		UE_API virtual FChildren* GetChildren() override;
		UE_API virtual bool ComputeVolatility() const override;
		UE_API virtual void Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		UE_API virtual FReply OnMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual FReply OnMouseMove(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual FReply OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
		UE_API virtual void OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent) override;
		UE_API virtual FReply OnMouseWheel(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

	private:
		// Maps the cursor to a normalized position over the track rect's travel span.
		UE_API float ComputeNormalizedValueFromCursor(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const;

		// The handle center's position along the travel axis for the current value.
		UE_API float ComputeHandleCenter(const FVector2f& InLocalSize, bool bInVertical) const;

		// The handle's draw offset: centered on the value along the travel axis, clamped inside the widget.
		UE_API FVector2f ComputeHandleOffset(const FVector2f& InLocalSize, bool bInVertical) const;

		// Handle size clamped to the widget area, so oversized settings never draw or hit-test outside it.
		UE_API FVector2f ComputeClampedHandleSize(const FVector2f& InLocalSize) const;

		// A strip's rendered size: authored cross size, travel length scaled with the widget from the desired size.
		UE_API FVector2f ComputeScaledStripSize(const FVector2f& InAuthoredSize, const FVector2f& InLocalSize) const;

		// Travel-axis length at which the strips render at their authored sizes: the longest authored desired, backplate, or track length.
		UE_API double ComputeTravelReferenceLength() const;

		// Cross-axis extent of the centered strips and handle, which the ruler sits beside.
		UE_API double ComputeBodyCrossSize(bool bInVertical) const;

		// Pushes the current orientation to the fill layers, which take constant orientations.
		UE_API void UpdateFillOrientation();

		// True when the cursor is over the visible shapes: the track strip (with its backplate) or the
		// handle itself. Presses outside are ignored so the widget's empty margins are not grabbable.
		UE_API bool IsCursorOverInteractiveArea(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const;

		FAudioToolkitSliderWidgetSettingsSlate Settings;

		float NormalizedValue = 0.0f;

		// Fill layers, back to front, arranged to the centered backplate / track rects; input stays on this widget.
		TSlotlessChildren<SWidget> Children;
		TSharedPtr<SAudioToolkitFillWidget> BackplateFill;
		TSharedPtr<SAudioToolkitFillWidget> TrackFill;
		TSharedPtr<SAudioToolkitFillWidget> ValueFill;

		// Hash lines beside the strips, spanning the full travel length; its insets line its travel up with the track.
		TSharedPtr<SAudioToolkitRulerWidget> Ruler;
		EAudioToolkitRulerSide RulerSide = RulerSettingsDefaults::Side;

		// White rounded-box brush tinted at draw time; rebuilt when the handle size or corner radius changes.
		FSlateRoundedBoxBrush HandleSolidBrush{ FLinearColor::White, 11.0f };

		// Modifier drag state (Ctrl fine 0.1x, Shift coarse 2x): relative adjustment from the anchor,
		// re-anchored when the modifier changes mid-drag. A multiplier of 1 means an unmodified absolute drag.
		FAudioToolkitValueControlDragState ModifierDragState;

		// True while the captured drag is anchored: engaged by a modifier at press or mid-drag, and kept
		// through a mid-drag modifier release so switching back to plain never jumps to the drifted cursor.
		bool bAnchoredDrag = false;

		// A Ctrl press that has not yet moved past the drag threshold; the bar reports no drag values while it is pending.
		FAudioToolkitValueControlResetClickState ResetClick;

		FOnAudioToolkitValueControlDragStarted OnDragStarted;
		FOnAudioToolkitValueControlDragged OnDragged;
		FOnAudioToolkitValueControlDragFinished OnDragFinished;
		FOnAudioToolkitValueControlWheel OnWheel;
		FOnAudioToolkitValueControlResetRequested OnResetRequested;

		// True when the handle brush is a material, which must repaint every frame to animate; the fill
		// layers carry their own animated state.
		bool bAnimatedHandle = false;
	};
}

#undef UE_API
