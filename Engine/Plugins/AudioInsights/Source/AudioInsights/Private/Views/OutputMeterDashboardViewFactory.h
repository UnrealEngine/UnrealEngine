// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioMeterChannelInfo.h"
#include "LoudnessMeterSettings.h"
#include "LoudnessMeterWidgetView.h"
#include "Providers/OutputMeterTraceProvider.h"
#include "Providers/SubmixTraceProvider.h"
#include "Views/SubmixDashboardViewFactory.h"

namespace UE::Audio::Insights
{
	class FOutputMeterDashboardViewFactory : public FTraceDashboardViewFactoryBase, public TSharedFromThis<FOutputMeterDashboardViewFactory>
	{
	public:
		FOutputMeterDashboardViewFactory(TSharedRef<FSubmixDashboardViewFactory> SubmixDashboard);
		virtual ~FOutputMeterDashboardViewFactory() = default;

		virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		virtual FText GetDisplayName() const override;
		virtual FName GetName() const override;
		virtual FSlateIcon GetIcon() const override;
		virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

	private:
		void InitLoudnessMeterWidgetView();

		void UpdateDataViewEntries();
		void UpdateAudioMeterInfo();
		void UpdateLoudnessValues();

		virtual void ProcessEntries(FTraceDashboardViewFactoryBase::EProcessReason Reason) override;

		TArray<FAudioMeterChannelInfo> GetAudioMeterChannelInfo() const;

		TSharedPtr<FOutputMeterTraceProvider> OutputMeterProvider;
		TArray<TSharedPtr<IDashboardDataViewEntry>> DataViewEntries;

		// Audio meter related members
		TSharedPtr<const FSubmixTraceProvider> SubmixProvider;
		TOptional<uint64> ProcessedUpdateId;
		FAudioMeterInfo AudioMeterInfo;

		// Loudness meters related members
		FLoudnessMeterSettings LoudnessMeterSettings;
		AudioWidgetsCore::FLoudnessMeterWidgetView LoudnessMeterWidgetView;
		float TruePeakMaxValueDb = MIN_VOLUME_DECIBELS;
		bool bIsLoudnessMeterInitialized = false;
	};
} // namespace UE::Audio::Insights

