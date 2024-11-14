// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioAnalyzerRack.h"
#include "AudioSpectrumAnalyzer.h"
#include "SAudioSpectrogram.h"

#include "AudioSpectrogram.generated.h"

namespace AudioWidgets
{
	/**
	 * Constructor parameters for the analyzer.
	 */
	struct AUDIOWIDGETS_API FAudioSpectrogramParams
	{
		int32 NumChannels = 1;
		Audio::FDeviceId AudioDeviceId = INDEX_NONE;
		TObjectPtr<UAudioBus> ExternalAudioBus = nullptr;

		TAttribute<EAudioSpectrumAnalyzerType> AnalyzerType = EAudioSpectrumAnalyzerType::FFT;
		TAttribute<EFFTSize> FFTAnalyzerFFTSize = EFFTSize::Max;
		TAttribute<EConstantQFFTSizeEnum> CQTAnalyzerFFTSize = EConstantQFFTSizeEnum::XXLarge;
		TAttribute<EAudioSpectrogramFrequencyAxisPixelBucketMode> FrequencyAxisPixelBucketMode = EAudioSpectrogramFrequencyAxisPixelBucketMode::Average;
		TAttribute<EAudioSpectrogramFrequencyAxisScale> FrequencyAxisScale = EAudioSpectrogramFrequencyAxisScale::Logarithmic;
		TAttribute<EAudioColorGradient> ColorMap = EAudioColorGradient::BlackToWhite;
		TAttribute<EOrientation> Orientation = EOrientation::Orient_Horizontal;

		FOnAnalyzerTypeMenuEntryClicked OnAnalyzerTypeMenuEntryClicked;
		FOnFFTAnalyzerFFTSizeMenuEntryClicked OnFFTAnalyzerFFTSizeMenuEntryClicked;
		FOnCQTAnalyzerFFTSizeMenuEntryClicked OnCQTAnalyzerFFTSizeMenuEntryClicked;
		FOnSpectrogramFrequencyAxisPixelBucketModeMenuEntryClicked OnFrequencyAxisPixelBucketModeMenuEntryClicked;
		FOnSpectrogramFrequencyAxisScaleMenuEntryClicked OnFrequencyAxisScaleMenuEntryClicked;
		FOnSpectrogramColorMapMenuEntryClicked OnColorMapMenuEntryClicked;
		FOnSpectrogramOrientationMenuEntryClicked OnOrientationMenuEntryClicked;
	};

	/**
	 * Owns an analyzer and a corresponding Slate widget for displaying the resulting spectra.
	 * Can either create an Audio Bus to analyze, or analyze the given Bus.
	 */
	class AUDIOWIDGETS_API FAudioSpectrogram : public IAudioAnalyzerRackUnit
	{
	public:
		static const FAudioAnalyzerRackUnitTypeInfo RackUnitTypeInfo;
		
		FAudioSpectrogram(const FAudioSpectrogramParams& Params);
		~FAudioSpectrogram();

		UAudioBus* GetAudioBus() const;

		TSharedRef<SWidget> GetWidget() const;

		void Init(int32 InNumChannels, Audio::FDeviceId InAudioDeviceId, TObjectPtr<UAudioBus> InExternalAudioBus = nullptr);

		// Begin IAudioAnalyzerRackUnit overrides.
		virtual void SetAudioBusInfo(const FAudioBusInfo& AudioBusInfo) override
		{
			Init(AudioBusInfo.AudioBus->GetNumChannels(), AudioBusInfo.AudioDeviceId, AudioBusInfo.AudioBus);
		}

		virtual TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args) const override;
		// End IAudioAnalyzerRackUnit overrides.

	protected:
		void StartAnalyzing(const EAudioSpectrumAnalyzerType InAnalyzerType);
		void StopAnalyzing();

		void OnSpectrumResults(USynesthesiaSpectrumAnalyzer* InSpectrumAnalyzer, int32 ChannelIndex, const TArray<FSynesthesiaSpectrumResults>& InSpectrumResultsArray);
		void OnConstantQResults(UConstantQAnalyzer* InSpectrumAnalyzer, int32 ChannelIndex, const TArray<FConstantQResults>& InSpectrumResultsArray);

		void ExtendSpectrumPlotContextMenu(FMenuBuilder& MenuBuilder);
		void BuildAnalyzerTypeSubMenu(FMenuBuilder& SubMenu);
		void BuildFFTSizeSubMenu(FMenuBuilder& SubMenu);

		EActiveTimerReturnType Update(double InCurrentTime, float InDeltaTime);

	private:
		static TSharedRef<IAudioAnalyzerRackUnit> MakeRackUnit(const FAudioAnalyzerRackUnitConstructParams& Params);

		void CreateSynesthesiaSpectrumAnalyzer();
		void ReleaseSynesthesiaSpectrumAnalyzer();

		void CreateConstantQAnalyzer();
		void ReleaseConstantQAnalyzer();

		void Teardown();

		/** Audio analyzer objects. */
		TStrongObjectPtr<USynesthesiaSpectrumAnalyzer> SpectrumAnalyzer;
		TStrongObjectPtr<UConstantQAnalyzer> ConstantQAnalyzer;

		/** The audio bus used for analysis. */
		TStrongObjectPtr<UAudioBus> AudioBus;

		/** Handles for results delegate for analyzers. */
		FDelegateHandle SpectrumResultsDelegateHandle;
		FDelegateHandle ConstantQResultsDelegateHandle;

		/** Analyzer settings. */
		TStrongObjectPtr<USynesthesiaSpectrumAnalysisSettings> SpectrumAnalysisSettings;
		TStrongObjectPtr<UConstantQSettings> ConstantQSettings;

		/** Slate widget for spectrum display */
		TSharedPtr<SAudioSpectrogram> Widget;
		TSharedPtr<const FExtensionBase> ContextMenuExtension;
		TSharedPtr<FActiveTimerHandle> ActiveTimer;

		Audio::FDeviceId AudioDeviceId = INDEX_NONE;
		bool bUseExternalAudioBus = false;

		TOptional<EAudioSpectrumAnalyzerType> ActiveAnalyzerType;
		TAttribute<EAudioSpectrumAnalyzerType> AnalyzerType;
		TAttribute<EFFTSize> FFTAnalyzerFFTSize;
		TAttribute<EConstantQFFTSizeEnum> CQTAnalyzerFFTSize;

		FOnAnalyzerTypeMenuEntryClicked OnAnalyzerTypeMenuEntryClicked;
		FOnFFTAnalyzerFFTSizeMenuEntryClicked OnFFTAnalyzerFFTSizeMenuEntryClicked;
		FOnCQTAnalyzerFFTSizeMenuEntryClicked OnCQTAnalyzerFFTSizeMenuEntryClicked;
	};
} // namespace AudioWidgets

USTRUCT()
struct FSpectrogramRackUnitSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = Spectrogram)
	EAudioSpectrumAnalyzerType AnalyzerType = EAudioSpectrumAnalyzerType::FFT;

	UPROPERTY(EditAnywhere, config, Category = Spectrogram, meta = (DisplayName = "FFT Size (FFT Analyzer)"))
	EFFTSize FFTAnalyzerFFTSize = EFFTSize::Max;

	UPROPERTY(EditAnywhere, config, Category = Spectrogram, meta = (DisplayName = "FFT Size (CQT Analyzer)"))
	EConstantQFFTSizeEnum CQTAnalyzerFFTSize = EConstantQFFTSizeEnum::XXLarge;

	UPROPERTY(EditAnywhere, config, Category = Spectrogram)
	EAudioSpectrogramFrequencyAxisPixelBucketMode PixelPlotMode = EAudioSpectrogramFrequencyAxisPixelBucketMode::Average;

	UPROPERTY(EditAnywhere, config, Category = Spectrogram)
	EAudioSpectrogramFrequencyAxisScale FrequencyScale = EAudioSpectrogramFrequencyAxisScale::Logarithmic;

	UPROPERTY(EditAnywhere, config, Category = Spectrogram)
	EAudioColorGradient ColorMap = EAudioColorGradient::BlackToWhite;

	UPROPERTY(EditAnywhere, config, Category = Spectrogram)
	TEnumAsByte<EOrientation> Orientation = EOrientation::Orient_Horizontal;
};
