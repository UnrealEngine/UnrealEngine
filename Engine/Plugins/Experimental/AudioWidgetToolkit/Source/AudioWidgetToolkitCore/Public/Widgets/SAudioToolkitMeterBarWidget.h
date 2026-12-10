// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Interfaces/IAudioDataReceiver.h"
#include "Settings/AudioToolkitMeterWidgetSettings.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	class IAudioToolkitProceduralFill;
	class SAudioToolkitFillWidget;

	/**
	 * A simple mono level bar: a background fill layer under a value bar fill layer, with optional peak and clipping lines on top.
	 */
	class SAudioToolkitMeterBarWidget : public SCompoundWidget, public IAudioDataReceiver<float>
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitMeterBarWidget)
			: _FillColor(FillPainterSettingsDefaults::GetDefaultFillColor())
			, _BackgroundColor(MeterWidgetSettingsDefaults::BarBackgroundColor)
			, _Orientation(TEnumAsByte<EOrientation>(MeterWidgetSettingsDefaults::Orientation))
			, _ShowBackground(FillPainterSettingsDefaults::bShowFill)
			, _Value(0.0f)
		{}
			SLATE_ARGUMENT(FAudioToolkitMeterWidgetSettings, Settings)

			// Style: bindable per-layer attributes; a bound attribute survives later SetSettings pushes.
			SLATE_ATTRIBUTE(FLinearColor, FillColor)
			SLATE_ATTRIBUTE(FLinearColor, BackgroundColor)
			SLATE_ATTRIBUTE(TEnumAsByte<EOrientation>, Orientation)
			SLATE_ATTRIBUTE(bool, ShowBackground)

			// Value
			SLATE_ATTRIBUTE(float, Value)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		// Pushes the style + behavior fields from a settings struct into the fill layers.
		// Caller-bound attributes are preserved; everything else is overwritten.
		UE_API void SetSettings(const FAudioToolkitMeterWidgetSettings& InSettings);

		// Sets the normalized level (0..1) and requests a repaint.
		UE_API void SetValue(float InValue);

		// Sets the normalized position (0..1) the value bar starts from, so it spans a range up to the level; 0 fills from the travel start.
		UE_API void SetValueStart(float InNormalizedStart);

		// Sets the normalized peak position (0..1) the peak line is drawn at; repaints only when it moved.
		UE_API void SetPeakValue(float InNormalizedPeak);

		// Sets the normalized position (0..1) the clipping line is drawn at; repaints only when it moved.
		UE_API void SetClippingValue(float InNormalizedClipping);

		// Marks the brush fill as animated (a material rather than a static texture), so the fill layers repaint continuously; the widget cannot tell the two apart itself.
		UE_API void SetAnimatedFill(bool bInAnimatedFill);

		// Injects the procedural fill content into the value bar, driven on a timer while FillMode is Procedural. Null disengages it.
		UE_API void SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill);

		// IAudioDataReceiver interface overrides
		virtual void SetData(const float& InValue) override { SetValue(InValue); }

		// SWidget interface overrides
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
		UE_API virtual bool ComputeVolatility() const override;
		UE_API virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;

	private:
		// Fill layers, back to front.
		TSharedPtr<SAudioToolkitFillWidget> BackgroundFill;
		TSharedPtr<SAudioToolkitFillWidget> BarFill;

		FVector2D DesiredSize = MeterWidgetSettingsDefaults::DesiredSize;

		// Travel axis of the peak and clipping lines; a bound attribute survives SetSettings pushes, like the fill layers'.
		TAttribute<TEnumAsByte<EOrientation>> Orientation = TEnumAsByte<EOrientation>(MeterWidgetSettingsDefaults::Orientation);

		// The fill layers' corner radius, so the peak and clipping lines stay inside the bar's rounded ends.
		float CornerRadius = MeterWidgetSettingsDefaults::CornerRadius;

		bool bShowPeak = MeterWidgetSettingsDefaults::bShowPeak;
		FLinearColor PeakColor = MeterWidgetSettingsDefaults::PeakColor;
		float PeakThickness = MeterWidgetSettingsDefaults::PeakThickness;
		float PeakValue = 0.0f;

		bool bShowClipping = MeterWidgetSettingsDefaults::bShowClipping;
		FLinearColor ClippingColor = MeterWidgetSettingsDefaults::ClippingColor;
		float ClippingThickness = MeterWidgetSettingsDefaults::ClippingThickness;
		float ClippingValue = 1.0f;
	};
}

#undef UE_API
