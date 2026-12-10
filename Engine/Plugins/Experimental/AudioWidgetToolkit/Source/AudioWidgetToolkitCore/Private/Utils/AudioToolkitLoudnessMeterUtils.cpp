// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/AudioToolkitLoudnessMeterUtils.h"

#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "AudioToolkitLoudnessMeterUtils"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitLoudnessMeterUtilsPrivate
	{
		bool IsLoudnessMetric(EAudioToolkitLoudnessMetric InMetric)
		{
			return InMetric == EAudioToolkitLoudnessMetric::Integrated || InMetric == EAudioToolkitLoudnessMetric::ShortTerm || InMetric == EAudioToolkitLoudnessMetric::Momentary;
		}
	}

	const FAudioToolkitLoudnessMetricDisplaySettings& LoudnessMeterUtils::GetDisplaySettings(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, EAudioToolkitLoudnessMetric InMetric)
	{
		return GetDisplaySettings(const_cast<FAudioToolkitLoudnessMeterPanelWidgetSettings&>(InSettings), InMetric);
	}

	FAudioToolkitLoudnessMetricDisplaySettings& LoudnessMeterUtils::GetDisplaySettings(FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, EAudioToolkitLoudnessMetric InMetric)
	{
		switch (InMetric)
		{
			case EAudioToolkitLoudnessMetric::ShortTerm:
				return InSettings.ShortTerm;

			case EAudioToolkitLoudnessMetric::Momentary:
				return InSettings.Momentary;

			case EAudioToolkitLoudnessMetric::LoudnessRange:
				return InSettings.LoudnessRange;

			case EAudioToolkitLoudnessMetric::TruePeak:
				return InSettings.TruePeak;

			default:
				return InSettings.Integrated;
		}
	}

	TArray<EAudioToolkitLoudnessMetric>& LoudnessMeterUtils::GetOrder(FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, ERow InRow)
	{
		return InRow == ERow::Values ? InSettings.ValueOrder : InSettings.MeterOrder;
	}

	bool LoudnessMeterUtils::IsShownInRow(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, EAudioToolkitLoudnessMetric InMetric, ERow InRow)
	{
		const FAudioToolkitLoudnessMetricDisplaySettings& DisplaySettings = GetDisplaySettings(InSettings, InMetric);

		return InRow == ERow::Values ? DisplaySettings.bShowValue : DisplaySettings.bShowMeter;
	}

	TArray<EAudioToolkitLoudnessMetric> LoudnessMeterUtils::MakeCompleteOrder(TConstArrayView<EAudioToolkitLoudnessMetric> InOrder)
	{
		TArray<EAudioToolkitLoudnessMetric> CompleteOrder;
		CompleteOrder.Reserve(NumMetrics);

		for (const EAudioToolkitLoudnessMetric Metric : InOrder)
		{
			if (static_cast<int32>(Metric) < NumMetrics)
			{
				CompleteOrder.AddUnique(Metric);
			}
		}

		for (int32 MetricIndex = 0; MetricIndex < NumMetrics; ++MetricIndex)
		{
			CompleteOrder.AddUnique(static_cast<EAudioToolkitLoudnessMetric>(MetricIndex));
		}

		return CompleteOrder;
	}

	TArray<EAudioToolkitLoudnessMetric> LoudnessMeterUtils::GetDisplayedMetrics(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings, ERow InRow)
	{
		TArray<EAudioToolkitLoudnessMetric> DisplayedMetrics = MakeCompleteOrder(InRow == ERow::Values ? InSettings.ValueOrder : InSettings.MeterOrder);

		DisplayedMetrics.RemoveAll([&InSettings, InRow](const EAudioToolkitLoudnessMetric InMetric)
		{
			return !IsShownInRow(InSettings, InMetric, InRow);
		});

		return DisplayedMetrics;
	}

	void LoudnessMeterUtils::MoveMetric(TArray<EAudioToolkitLoudnessMetric>& InOutOrder, EAudioToolkitLoudnessMetric InDragged, EAudioToolkitLoudnessMetric InDroppedOnto, bool bInInsertAfter)
	{
		if (InDragged == InDroppedOnto)
		{
			return;
		}

		InOutOrder = MakeCompleteOrder(InOutOrder);
		InOutOrder.Remove(InDragged);

		const int32 DroppedOntoIndex = InOutOrder.Find(InDroppedOnto);
		InOutOrder.Insert(InDragged, bInInsertAfter ? DroppedOntoIndex + 1 : DroppedOntoIndex);
	}

	bool LoudnessMeterUtils::SupportsHoldMax(EAudioToolkitLoudnessMetric InMetric)
	{
		return InMetric == EAudioToolkitLoudnessMetric::ShortTerm || InMetric == EAudioToolkitLoudnessMetric::Momentary || InMetric == EAudioToolkitLoudnessMetric::TruePeak;
	}

	TOptional<float> LoudnessMeterUtils::GetLevel(const FAudioToolkitLoudnessValues& InValues, EAudioToolkitLoudnessMetric InMetric)
	{
		switch (InMetric)
		{
			case EAudioToolkitLoudnessMetric::ShortTerm:
				return InValues.ShortTermLoudness;

			case EAudioToolkitLoudnessMetric::Momentary:
				return InValues.MomentaryLoudness;

			case EAudioToolkitLoudnessMetric::LoudnessRange:
				return InValues.LoudnessRange.IsSet() ? TOptional<float>(InValues.LoudnessRange->Size()) : TOptional<float>();

			case EAudioToolkitLoudnessMetric::TruePeak:
				return InValues.TruePeakDb;

			default:
				return InValues.IntegratedLoudness;
		}
	}

	float LoudnessMeterUtils::ToDisplayedLoudness(float InLoudness, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
	{
		return InSettings.bRelativeScale ? InLoudness - static_cast<float>(InSettings.Target) : InLoudness;
	}

	float LoudnessMeterUtils::ToDisplayedLevel(float InLevel, EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
	{
		using namespace AudioToolkitLoudnessMeterUtilsPrivate;

		return IsLoudnessMetric(InMetric) ? ToDisplayedLoudness(InLevel, InSettings) : InLevel;
	}

	FFloatInterval LoudnessMeterUtils::ComputeScaleRange(EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
	{
		const float ScaleTop = static_cast<float>(InSettings.ScaleOffset);
		const float ScaleBottom = ScaleTop - static_cast<float>(FMath::Max(InSettings.ScaleRange, 1));

		// The true peak's scale stays in dB; the loudness range bar spans loudness levels, so it follows the loudness scale.
		if (InMetric == EAudioToolkitLoudnessMetric::TruePeak)
		{
			return FFloatInterval(ScaleBottom, ScaleTop);
		}

		return FFloatInterval(ToDisplayedLoudness(ScaleBottom, InSettings), ToDisplayedLoudness(ScaleTop, InSettings));
	}

	TOptional<float> LoudnessMeterUtils::GetDisplayedReferenceLevel(EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
	{
		if (InMetric == EAudioToolkitLoudnessMetric::TruePeak)
		{
			return InSettings.TruePeakLimit;
		}
		else if (InMetric == EAudioToolkitLoudnessMetric::LoudnessRange)
		{
			return TOptional<float>();
		}

		return ToDisplayedLoudness(static_cast<float>(InSettings.Target), InSettings);
	}

	bool LoudnessMeterUtils::IsAboveReference(EAudioToolkitLoudnessMetric InMetric, float InLevel, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
	{
		if (InMetric == EAudioToolkitLoudnessMetric::TruePeak)
		{
			return InLevel > InSettings.TruePeakLimit;
		}
		else if (InMetric == EAudioToolkitLoudnessMetric::LoudnessRange)
		{
			return false;
		}

		return InLevel > static_cast<float>(InSettings.Target);
	}

	FText LoudnessMeterUtils::FormatLevelText(EAudioToolkitLoudnessMetric InMetric, const TOptional<float>& InLevel, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
	{
		// The loudness range is a size, never minus infinity.
		const bool bLoudnessRange = InMetric == EAudioToolkitLoudnessMetric::LoudnessRange;

		if (bLoudnessRange && !InLevel.IsSet())
		{
			return FText::GetEmpty();
		}

		// An unset level (silence, or nothing measured yet) reads minus infinity, as in the Audio Insights loudness meter.
		if (!bLoudnessRange && (!InLevel.IsSet() || InLevel.GetValue() <= MinusInfinityLevel))
		{
			// Minus and the infinity sign (U+221E), spelled as code points to keep the source ASCII.
			const TCHAR MinusInfinity[] = { TEXT('-'), static_cast<TCHAR>(0x221E), TEXT('\0') };

			return FText::FromString(MinusInfinity);
		}

		const FNumberFormattingOptions NumberFormattingOptions = FNumberFormattingOptions()
			.SetMinimumFractionalDigits(1)
			.SetMaximumFractionalDigits(1);

		return FText::AsNumber(ToDisplayedLevel(InLevel.GetValue(), InMetric, InSettings), &NumberFormattingOptions);
	}

	FText LoudnessMeterUtils::GetUnitsText(EAudioToolkitLoudnessMetric InMetric, const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
	{
		if (InMetric == EAudioToolkitLoudnessMetric::TruePeak)
		{
			return INVTEXT("dB");
		}
		else if (InMetric == EAudioToolkitLoudnessMetric::LoudnessRange || InSettings.bRelativeScale)
		{
			return INVTEXT("LU");
		}

		return INVTEXT("LUFS");
	}

	FText LoudnessMeterUtils::GetDisplayName(EAudioToolkitLoudnessMetric InMetric)
	{
		switch (InMetric)
		{
			case EAudioToolkitLoudnessMetric::ShortTerm:
				return LOCTEXT("ShortTermDisplayName", "Short Term");

			case EAudioToolkitLoudnessMetric::Momentary:
				return LOCTEXT("MomentaryDisplayName", "Momentary");

			case EAudioToolkitLoudnessMetric::LoudnessRange:
				return LOCTEXT("LoudnessRangeDisplayName", "Range");

			case EAudioToolkitLoudnessMetric::TruePeak:
				return LOCTEXT("TruePeakDisplayName", "True Peak");

			default:
				return LOCTEXT("IntegratedDisplayName", "Integrated");
		}
	}
}

#undef LOCTEXT_NAMESPACE
