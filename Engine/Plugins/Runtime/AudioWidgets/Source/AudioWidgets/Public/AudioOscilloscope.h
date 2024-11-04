// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioAnalyzerRack.h"
#include "AudioDefines.h"
#include "AudioOscilloscopePanelStyle.h"
#include "AudioWidgetsEnums.h"
#include "SAudioOscilloscopePanelWidget.h"
#include "Sound/AudioBus.h"
#include "UObject/StrongObjectPtr.h"
#include "WaveformAudioSamplesDataProvider.h"

class SAudioOscilloscopePanelWidget;

namespace AudioWidgets
{
	class FWaveformAudioSamplesDataProvider;

	class AUDIOWIDGETS_API FAudioOscilloscope : public IAudioAnalyzerRackUnit
	{
	public:
		static const FAudioAnalyzerRackUnitTypeInfo RackUnitTypeInfo;

		FAudioOscilloscope(Audio::FDeviceId InAudioDeviceId,
			const uint32 InNumChannels,
			const float InTimeWindowMs,
			const float InMaxTimeWindowMs,
			const float InAnalysisPeriodMs,
			const EAudioPanelLayoutType InPanelLayoutType,
			const FAudioOscilloscopePanelStyle* InOscilloscopePanelStyle = nullptr,
			TObjectPtr<UAudioBus> InExternalAudioBus = nullptr);

		void CreateAudioBus(const uint32 InNumChannels);

		void CreateDataProvider(Audio::FDeviceId InAudioDeviceId,
			const float InTimeWindowMs,
			const float InMaxTimeWindowMs,
			const float InAnalysisPeriodMs,
			const EAudioPanelLayoutType InPanelLayoutType);

		void CreateOscilloscopeWidget(const uint32 InNumChannels, const EAudioPanelLayoutType InPanelLayoutType, const FAudioOscilloscopePanelStyle* InOscilloscopePanelStyle = nullptr);

		virtual void StartProcessing() override;
		virtual void StopProcessing() override;

		UAudioBus* GetAudioBus() const;
		TSharedRef<SWidget> GetPanelWidget() const;

		// Begin IAudioAnalyzerRackUnit overrides.
		virtual void SetAudioBusInfo(const FAudioBusInfo& AudioBusInfo) override;
		virtual TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args) const override;
		// End IAudioAnalyzerRackUnit overrides.

	private:
		static TSharedRef<IAudioAnalyzerRackUnit> MakeRackUnit(const FAudioAnalyzerRackUnitConstructParams& Params);
		static constexpr float RackUnitTimeWindowMs = 10.0f;
		static constexpr float RackUnitMaxTimeWindowMs = 10.0f;
		static constexpr float RackUnitAnalysisPeriodMs = 10.0f;
		static constexpr EAudioPanelLayoutType RackUnitPanelLayoutType = EAudioPanelLayoutType::Basic;

		FAudioOscilloscopePanelStyle OscilloscopePanelStyle;

		TSharedPtr<FWaveformAudioSamplesDataProvider> AudioSamplesDataProvider = nullptr;
		TSharedPtr<SAudioOscilloscopePanelWidget> OscilloscopePanelWidget      = nullptr;

		TStrongObjectPtr<UAudioBus> AudioBus = nullptr;
	};
} // namespace AudioWidgets
