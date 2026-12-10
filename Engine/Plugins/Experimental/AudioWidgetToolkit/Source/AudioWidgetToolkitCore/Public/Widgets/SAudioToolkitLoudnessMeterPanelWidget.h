// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StaticArray.h"
#include "DataSources/AudioToolkitLoudnessValues.h"
#include "Fonts/SlateFontInfo.h"
#include "Input/Reply.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Optional.h"
#include "Settings/AudioToolkitLoudnessMeterPanelWidgetSettings.h"
#include "Settings/AudioToolkitMeterWidgetSettings.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Utils/AudioToolkitLoudnessMeterUtils.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	class SAudioToolkitFillWidget;
	class SAudioToolkitLoudnessMetricTileView;
	class SAudioToolkitMeterWidget;
	struct FAudioToolkitLoudnessMetricTileItem;

	// Fired with the panel's settings after the user changed them from the panel.
	DECLARE_DELEGATE_OneParam(FOnAudioToolkitLoudnessMeterSettingsChanged, const FAudioToolkitLoudnessMeterPanelWidgetSettings& /*InSettings*/);

	/**
	 * Loudness numbers and bars against a target, as the Audio Insights loudness meter shows them: a header with the
	 * analysis time, the reference levels, a row of number tiles and a row of bar tiles. Tiles can be dragged to reorder a
	 * row or to move a metric to the other row. The panel only draws; the values arrive through SetData, typically from an
	 * FAudioToolkitLoudnessProvider. The options menu opens by right click or from a header button, per the settings.
	 */
	class SAudioToolkitLoudnessMeterPanelWidget
		: public SCompoundWidget
		, public IAudioDataReceiver<FAudioToolkitLoudnessValues>
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitLoudnessMeterPanelWidget)
		{}
			SLATE_ARGUMENT(FAudioToolkitLoudnessMeterPanelWidgetSettings, Settings)

			// Fired by the timer's reset button; the host restarts the analysis (FAudioToolkitLoudnessProvider::Reset). The
			// button shows only while this is bound.
			SLATE_EVENT(FSimpleDelegate, OnResetAnalysis)

			// Fired once an edit from the panel is done, so a host can store the settings: a toggle, a drag and drop, a
			// committed number, a closed color picker or a color reset. Edits apply live before that; the panel keeps them.
			SLATE_EVENT(FOnAudioToolkitLoudnessMeterSettingsChanged, OnSettingsChanged)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		UE_API void SetSettings(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

		// The settings with the user's edits from the panel.
		UE_API const FAudioToolkitLoudnessMeterPanelWidgetSettings& GetSettings() const;

		// The level a metric's tile in the row shows: its highest value since the last reset while the tile holds it, else
		// the latest value. Measured units (LUFS, dBTP, LU for the loudness range size), unset when not measured.
		UE_API TOptional<float> GetDisplayedLevel(EAudioToolkitLoudnessMetric InMetric, LoudnessMeterUtils::ERow InRow) const;

		// Forgets the metric's highest value, as a click on a tile that holds it does.
		UE_API void ResetMaxLevel(EAudioToolkitLoudnessMetric InMetric);

		// Marks the background's brush as an animated material, so it repaints continuously. Set by the UMG wrapper, the
		// only side that can tell a material from a texture.
		UE_API void SetBackgroundAnimated(bool bInAnimated);

		// IAudioDataReceiver interface overrides
		// The latest values; an empty result or a drop in analysis time (a restart) also forgets the highest values.
		// Game thread only: register the panel inline only with a provider that delivers on the game thread.
		// A provider on another thread feeds the panel through a TAudioThreadSafeDataReceiver read on the game thread.
		UE_API virtual void SetData(const FAudioToolkitLoudnessValues& InData) override;

		// SWidget interface overrides
		UE_API virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

	private:
		using FMetricItemRef = TSharedRef<FAudioToolkitLoudnessMetricTileItem>;

		// What a bar's style depends on besides the settings, so a value change restyles the bars only when it changes.
		struct FMeterStyleKey
		{
			bool operator==(const FMeterStyleKey& InOther) const = default;

			bool bShowPeak = false;
			bool bPeakAboveReference = false;
		};

		// When RefreshMeters restyles a metric's bars: after a settings change, or only when their style key changed.
		enum class EMeterRestyle : uint8
		{
			Always,
			IfStyleKeyChanged
		};

		TSharedRef<SWidget> MakeHeader();
		TSharedRef<SWidget> MakeReferenceLevels();
		TSharedRef<SAudioToolkitLoudnessMetricTileView> MakeTileView(LoudnessMeterUtils::ERow InRow);

		// The content of a metric's tile in the row; also the drag decorator's.
		TSharedRef<SWidget> MakeTileContent(EAudioToolkitLoudnessMetric InMetric, LoudnessMeterUtils::ERow InRow);
		TSharedRef<SWidget> MakeReadout(EAudioToolkitLoudnessMetric InMetric, LoudnessMeterUtils::ERow InRow);
		TSharedRef<SWidget> MakeMeter(EAudioToolkitLoudnessMetric InMetric);
		TSharedRef<SWidget> MakeHoldMaxToggle(EAudioToolkitLoudnessMetric InMetric, LoudnessMeterUtils::ERow InRow);

		// The options menu, for the right click and the header button alike.
		TSharedRef<SWidget> BuildOptionsMenu();

		// Shows an edit from the panel; CommitSettingsEdit also tells the host the edit is done.
		void ApplySettingsEdit();
		void CommitSettingsEdit();
		void NotifySettingsChanged() const;

		// Lists the tiles each row shows, from the settings.
		void RefreshTileItems();

		FAudioToolkitMeterWidgetSettings MakeMeterSettings(EAudioToolkitLoudnessMetric InMetric) const;
		FMeterStyleKey MakeMeterStyleKey(EAudioToolkitLoudnessMetric InMetric) const;
		void RefreshMeterValues(EAudioToolkitLoudnessMetric InMetric, SAudioToolkitMeterWidget& InMeter) const;

		// Restyles every live bar as InRestyle asks, then refreshes its values.
		void RefreshMeters(EMeterRestyle InRestyle);

		// Tile view callbacks; a drop's edits are applied as reported, and the host is told once the drop is finished.
		void HandleSetShowItem(const FMetricItemRef& InItem, bool bInShow, LoudnessMeterUtils::ERow InRow);
		void HandleReorderItems(const FMetricItemRef& InItemDroppedOnto, bool bInInsertAfter, const FMetricItemRef& InDraggedItem, LoudnessMeterUtils::ERow InRow);
		void HandleTileClicked(FMetricItemRef InItem, LoudnessMeterUtils::ERow InRow);

		// A tile view takes every right click, so it opens the options menu itself when the panel would.
		TSharedPtr<SWidget> HandleTileViewContextMenuOpening();

		// Attribute getters
		FText GetLevelText(EAudioToolkitLoudnessMetric InMetric, LoudnessMeterUtils::ERow InRow) const;
		FText GetUnitsText(EAudioToolkitLoudnessMetric InMetric) const;
		FSlateColor GetReadoutColor(EAudioToolkitLoudnessMetric InMetric, LoudnessMeterUtils::ERow InRow) const;
		FText GetAnalysisTimeText() const;
		FText GetTargetText() const;
		FText GetTruePeakLimitText() const;
		FSlateFontInfo GetValueFont() const;
		FSlateFontInfo GetUnitsFont() const;
		FSlateFontInfo GetNameFont() const;
		EVisibility GetTimerVisibility() const;
		EVisibility GetSettingsButtonVisibility() const;
		EVisibility GetValuesRowVisibility() const;
		float GetMeterTileWidth() const;
		float GetMeterTileHeight() const;

		TSharedPtr<SAudioToolkitFillWidget> BackgroundFill;
		TSharedPtr<SAudioToolkitLoudnessMetricTileView> ValuesTileView;
		TSharedPtr<SAudioToolkitLoudnessMetricTileView> MetersTileView;

		FAudioToolkitLoudnessMeterPanelWidgetSettings Settings;
		FAudioToolkitLoudnessValues LatestValues;

		// Highest level per metric since the last reset; set only for the metrics that can hold it.
		TStaticArray<TOptional<float>, LoudnessMeterUtils::NumMetrics> MaxLevels;

		// One item per metric, in the enum's order: the tile views tell metrics apart by these.
		TArray<FMetricItemRef> MetricItems;

		// The tiles each row shows, in order; the tile views' item sources.
		TArray<FMetricItemRef> ValueTileItems;
		TArray<FMetricItemRef> MeterTileItems;

		// Live bars per metric, so values are pushed to them; a tile and its drag decorator each have one.
		TStaticArray<TArray<TWeakPtr<SAudioToolkitMeterWidget>>, LoudnessMeterUtils::NumMetrics> MeterWidgets;
		TStaticArray<FMeterStyleKey, LoudnessMeterUtils::NumMetrics> AppliedMeterStyleKeys;

		FSimpleDelegate OnResetAnalysis;
		FOnAudioToolkitLoudnessMeterSettingsChanged OnSettingsChanged;
	};
}

#undef UE_API
