// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataSources/AudioToolkitLoudnessValues.h"
#include "Internationalization/Text.h"
#include "Math/Interval.h"
#include "Misc/Optional.h"
#include "Settings/AudioToolkitLoudnessMeterPanelWidgetSettings.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

// What the loudness meter panel shows for each metric, kept apart from the widgets so it can be tested on its own.
namespace UE::Audio::WidgetToolkit::LoudnessMeterUtils
{
	// The two rows of tiles: numbers, then bars.
	enum class ERow : uint8
	{
		Values,
		Meters
	};

	constexpr int32 NumMetrics = static_cast<int32>(EAudioToolkitLoudnessMetric::TruePeak) + 1;

	// A level at or below this reads as minus infinity: the floor Audio::ConvertToDecibels gives silence, the engine's
	// MIN_VOLUME_DECIBELS.
	constexpr float MinusInfinityLevel = -160.0f;

	UE_API const FAudioToolkitLoudnessMetricDisplaySettings& GetDisplaySettings(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, EAudioToolkitLoudnessMetric InMetric);
	UE_API FAudioToolkitLoudnessMetricDisplaySettings& GetDisplaySettings(FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, EAudioToolkitLoudnessMetric InMetric);

	UE_API TArray<EAudioToolkitLoudnessMetric>& GetOrder(FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, ERow InRow);

	// Whether the metric has a tile in the row.
	UE_API bool IsShownInRow(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, EAudioToolkitLoudnessMetric InMetric, ERow InRow);

	// The metrics with a tile in the row, in the row's order: a metric listed twice keeps its first place, and one not
	// listed goes at the end.
	UE_API TArray<EAudioToolkitLoudnessMetric> GetDisplayedMetrics(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, ERow InRow);

	// Every metric once, in InOrder's order first, then the ones it misses.
	UE_API TArray<EAudioToolkitLoudnessMetric> MakeCompleteOrder(TConstArrayView<EAudioToolkitLoudnessMetric> InOrder);

	// Moves InDragged next to InDroppedOnto, after it when bInInsertAfter; the order is made complete first. Does nothing
	// when both are the same metric.
	UE_API void MoveMetric(TArray<EAudioToolkitLoudnessMetric>& InOutOrder, EAudioToolkitLoudnessMetric InDragged, EAudioToolkitLoudnessMetric InDroppedOnto, bool bInInsertAfter);

	// Short Term, Momentary and True Peak can hold their highest value.
	UE_API bool SupportsHoldMax(EAudioToolkitLoudnessMetric InMetric);

	// The metric's measured level: LUFS, dBTP for the true peak, the size in LU for the loudness range.
	UE_API TOptional<float> GetLevel(const FAudioToolkitLoudnessValues& InValues, EAudioToolkitLoudnessMetric InMetric);

	// A loudness in LUFS as the panel shows it: in LU against the target on the relative scale.
	UE_API float ToDisplayedLoudness(float InLoudness, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// InLevel as the panel shows it: ToDisplayedLoudness for a loudness metric. The true peak and the loudness range size
	// are shown as they are.
	UE_API float ToDisplayedLevel(float InLevel, EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// The metric's bar scale, in displayed units.
	UE_API FFloatInterval ComputeScaleRange(EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// The level the metric's bar marks, in displayed units: the target for a loudness metric, the limit for the true peak,
	// none for the loudness range.
	UE_API TOptional<float> GetDisplayedReferenceLevel(EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// Whether a measured level is over the metric's reference level, which the panel shows in red.
	UE_API bool IsAboveReference(EAudioToolkitLoudnessMetric InMetric, float InLevel, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// A level as the panel's number: minus infinity when unset or at the floor (an unset loudness range reads empty), else one
	// decimal in displayed units.
	UE_API FText FormatLevelText(EAudioToolkitLoudnessMetric InMetric, const TOptional<float>& InLevel, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// dB for the true peak; LU for the loudness range and on the relative scale; LUFS otherwise.
	UE_API FText GetUnitsText(EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	UE_API FText GetDisplayName(EAudioToolkitLoudnessMetric InMetric);
}

#undef UE_API
