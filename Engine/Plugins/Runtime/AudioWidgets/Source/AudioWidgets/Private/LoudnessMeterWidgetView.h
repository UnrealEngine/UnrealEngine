// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ObservableArray.h"
#include "Framework/SlateDelegates.h"
#include "Widgets/SWidget.h"
#include "Widgets/SWindow.h"

namespace AudioWidgets
{
	/**
	 * A widget that displays various loudness metrics as numeric values and/or meters.
	 * Could be moved to AudioWidgetsCore Public once API is stable.
	 */
	class FLoudnessMeterWidgetView
	{
	public:
		static FLinearColor GetDefaultMeterColor();

		struct FLoudnessMetric
		{
			FName Name;
			FText DisplayName;
			TAttribute<TOptional<float>> Value;
			TAttribute<bool> bShowValue = false;
			TAttribute<bool> bShowMeter = false;
			FSimpleDelegate OnShowValueToggleRequested;
			FSimpleDelegate OnShowMeterToggleRequested;
			TAttribute<FLinearColor> Color = GetDefaultMeterColor();
			FOnLinearColorValueChanged OnColorChanged;
			FOnWindowClosed OnColorPickerWindowClosed;
			FSimpleDelegate OnResetColorRequested;
		};

		struct FTimerPanelParams
		{
			TAttribute<FTimespan> AnalysisTime = FTimespan::Zero();
			FOnClicked OnResetButtonClicked;
			TAttribute<bool> bIsVisible = false;
			FSimpleDelegate OnVisibilityToggleRequested;
		};

		DECLARE_DELEGATE_OneParam(FOnIntValueChanged, int /*NewValue*/);
		DECLARE_DELEGATE_TwoParams(FOnIntValueCommitted, int /*NewValue*/, ETextCommit::Type /*CommitType*/);

		struct FLoudnessScaleParams
		{
			TAttribute<int> Range = 60;
			FOnIntValueChanged OnRangeValueChanged;
			FOnIntValueCommitted OnRangeValueCommitted;

			TAttribute<int> Offset = 0;
			FOnIntValueChanged OnOffsetValueChanged;
			FOnIntValueCommitted OnOffsetValueCommitted;

			TAttribute<int> Target = -23;
			FOnIntValueChanged OnTargetValueChanged;
			FOnIntValueCommitted OnTargetValueCommitted;

			TAttribute<bool> bRelativeScale = false;
			FSimpleDelegate OnRelativeScaleToggleRequested;
		};

		FLoudnessMeterWidgetView();
		~FLoudnessMeterWidgetView();

		void InitTimerPanel(const FTimerPanelParams& InTimerPanelParams);
		void InitLoudnessScale(const FLoudnessScaleParams& InLoudnessScaleParams);

		TSharedRef<SWidget> MakeWidget() const;

		void AddLoudnessMetric(const FLoudnessMetric& LoudnessMetric);
		void RefreshVisibleLoudnessMetrics();

	private:
		using FLoudnessMetricRef = TSharedRef<const FLoudnessMetric>;
		using FLoudnessMetricRefArray = UE::Slate::Containers::TObservableArray<FLoudnessMetricRef>;

		TSharedRef<FLoudnessMetricRefArray> LoudnessMetrics;
		TSharedRef<FLoudnessMetricRefArray> NumericValues;
		TSharedRef<FLoudnessMetricRefArray> MeterValues;
		FTimerPanelParams TimerPanelParams;
		FLoudnessScaleParams LoudnessScaleParams;
	};
} // namespace AudioWidgets
