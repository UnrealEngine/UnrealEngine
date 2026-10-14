// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAudioDataReceiver.h"
#include "Interfaces/IAudioDataValueProvider.h"
#include "Layout/Margin.h"
#include "Misc/Optional.h"
#include "Settings/AudioToolkitMeterWidgetSettings.h"
#include "Templates/Function.h"
#include "Utils/AudioToolkitValueMapper.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	class FAudioToolkitValueControlProvider;
	class IAudioToolkitProceduralFill;
	class SAudioToolkitFillWidget;
	class SAudioToolkitMeterBarWidget;
	class SAudioToolkitRulerWidget;
	class SAudioToolkitValueTextWidget;

	DECLARE_DELEGATE_OneParam(FOnAudioToolkitMeterValueCommitted, float);

	/**
	 * A level meter composed of the core bar, a ruler, and a value readout (read-only by default). The level arrives
	 * normalized (0..1, the envelope's linear amplitude) and fills the bar; the shared value mapping alone decides the
	 * displayed value, so the readout and the ruler always agree with the bar.
	 */
	class SAudioToolkitMeterWidget : public SCompoundWidget, public IAudioDataReceiver<float>
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitMeterWidget)
			: _Value(0.0f)
		{}
			SLATE_ARGUMENT(FAudioToolkitMeterWidgetSettings, Settings)

			// Initial normalized level, 0..1.
			SLATE_ARGUMENT(float, Value)

			// Provider this widget publishes its normalized bar position into. Supply one owned by a persistent object
			// (the UMG wrapper passes its own) so receiver registrations survive Slate rebuilds; when null, the widget
			// creates its own.
			SLATE_ARGUMENT(TSharedPtr<FAudioToolkitValueControlProvider>, ValueProvider)

			// Fired with the new normalized level when the user commits a typed value into an editable readout.
			SLATE_EVENT(FOnAudioToolkitMeterValueCommitted, OnValueCommitted)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		// Pushes the style, ruler, and behavior settings, reconfigures the mapping, and re-derives the display.
		UE_API void SetSettings(const FAudioToolkitMeterWidgetSettings& InSettings);

		// Sets the normalized level (0..1); non-finite input reads as 0. Decibels mapping reads it as linear amplitude,
		// the other mappings as the bar's travel.
		UE_API void SetValue(float InNormalizedValue);

		// Sets the normalized peak level (0..1) the peak line and, optionally, the readout show; non-finite input reads as 0.
		UE_API void SetPeakValue(float InNormalizedPeak);

		// Sets the normalized clipping level (0..1) the clipping line marks; non-finite input reads as 0.
		UE_API void SetClippingValue(float InNormalizedClipping);

		// Custom-mode mapping function of travel f: [0,1] -> value, whose output defines the range (see
		// FAudioToolkitValueMapper). Null resets to the identity mapping.
		UE_API void SetCustomMapping(TFunction<float(float)> InMappingFunction);

		// Marks the bar's brush fills as animated (materials rather than static textures), so the bar repaints continuously.
		UE_API void SetAnimatedFill(bool bInAnimatedFill);

		// Marks the background's brush as an animated material, so it repaints continuously.
		UE_API void SetBackgroundAnimated(bool bInAnimated);

		// Injects the bar's procedural fill content. Null disengages it.
		UE_API void SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill);

		// Provider fanning out the normalized bar position whenever it changes. Game-thread producer.
		UE_API TSharedRef<IAudioDataValueProvider<float>> GetValueProvider() const;

		// IAudioDataReceiver interface overrides
		virtual void SetData(const float& InValue) override { SetValue(InValue); }

	private:
		// Re-slots the bar, ruler, and readout for the orientation, ruler side, and label position; skips when all match
		// what ChildSlot was last built for.
		void RebuildLayout(const FAudioToolkitMeterWidgetSettings& InSettings);

		// Copies the mapper into the ruler, refreshes the readout's grid and width, and re-derives the display.
		void HandleMappingChanged();

		// Maps CurrentNormalizedValue, CurrentNormalizedPeak, and CurrentNormalizedClipping into the bar and the readout;
		// publishes the bar position when it changed.
		void RefreshDisplayedValue();

		void HandleTextCommitted(float InTypedValue);

		EVisibility GetLabelVisibility() const;

		// Room between the background's edges and the grid: the Background Padding, plus room for the ruler's end labels,
		// which center on their hashes and overhang the bar ends by half a label.
		FMargin GetContentPadding() const;

		// Room beside the bar the readout may spill into when it is wider than the bar: the ruler's cell.
		FMargin GetReadoutOverflowRoom() const;

		// Whole-widget background layer, hit-test invisible, and the room it leaves around the grid.
		TSharedPtr<SAudioToolkitFillWidget> BackgroundFill;
		FMargin BackgroundPadding = MeterWidgetSettingsDefaults::BackgroundPadding;

		TSharedPtr<SAudioToolkitMeterBarWidget> Bar;
		TSharedPtr<SAudioToolkitRulerWidget> Ruler;
		TSharedPtr<SAudioToolkitValueTextWidget> ValueLabel;

		// Wraps ValueLabel, centering it on the bar's cell while letting it overflow into the ruler's.
		TSharedPtr<SWidget> ReadoutPanel;
		TSharedPtr<FAudioToolkitValueControlProvider> ValueProvider;

		FAudioToolkitValueMapper Mapper;
		FAudioToolkitValueControlBehaviorSettingsSlate BehaviorSettings;

		// Layout inputs the current ChildSlot arrangement was built for; unset until the first build.
		TOptional<EOrientation> BuiltOrientation;
		EAudioToolkitRulerSide BuiltRulerSide = RulerSettingsDefaults::Side;
		EAudioToolkitValueControlLabelPosition BuiltLabelPosition = EAudioToolkitValueControlLabelPosition::Head;

		// The only value state (level, peak, and clipping): settings and mapping changes re-derive the display from it.
		float CurrentNormalizedValue = 0.0f;
		float CurrentNormalizedPeak = 0.0f;
		float CurrentNormalizedClipping = 1.0f;

		bool bLabelDisplaysPeak = MeterWidgetSettingsDefaults::bLabelDisplaysPeak;

		// Unset until the first publish, so the first derived position always reaches the provider.
		TOptional<float> PublishedNormalizedValue;

		FOnAudioToolkitMeterValueCommitted OnValueCommitted;
	};
}

#undef UE_API
