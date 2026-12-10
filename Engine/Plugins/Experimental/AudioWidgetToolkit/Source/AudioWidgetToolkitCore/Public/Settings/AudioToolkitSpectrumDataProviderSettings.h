// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/UnrealMathUtility.h"
#include "UObject/ObjectMacros.h"

#include "AudioToolkitSpectrumDataProviderSettings.generated.h"

// Number of samples in each FFT.
// Larger sizes resolve frequency more finely and react more slowly.
// The sizes are those of the AudioWidgets spectrum analyzer and spectrogram, which go up to 4096.
UENUM(BlueprintType)
enum class EAudioToolkitSpectrumFFTSize : uint8
{
	Min_64 UMETA(DisplayName = "64"),
	Small_256 UMETA(DisplayName = "256"),
	Medium_512 UMETA(DisplayName = "512"),
	Large_1024 UMETA(DisplayName = "1024"),
	VeryLarge_2048 UMETA(DisplayName = "2048"),
	Max_4096 UMETA(DisplayName = "4096")
};

// How each block of samples becomes a spectrum.
UENUM(BlueprintType)
enum class EAudioToolkitSpectrumAnalyzerType : uint8
{
	FFT UMETA(ToolTip = "Fast Fourier Transform: bins spaced evenly in Hz."),
	CQT UMETA(ToolTip = "Constant-Q Transform: bands spaced evenly in log frequency.")
};

// Number of samples in each constant-Q analysis.
// The sizes are those of the AudioWidgets constant-Q analyzer.
UENUM(BlueprintType)
enum class EAudioToolkitConstantQFFTSize : uint8
{
	Min_64 UMETA(DisplayName = "64"),
	XXSmall_128 UMETA(DisplayName = "128"),
	XSmall_256 UMETA(DisplayName = "256"),
	Small_512 UMETA(DisplayName = "512"),
	Medium_1024 UMETA(DisplayName = "1024"),
	Large_2048 UMETA(DisplayName = "2048"),
	XLarge_4096 UMETA(DisplayName = "4096"),
	XXLarge_8192 UMETA(DisplayName = "8192"),
	Max_16384 UMETA(DisplayName = "16384")
};

// Window applied to each block of samples before its FFT.
UENUM(BlueprintType)
enum class EAudioToolkitSpectrumWindowType : uint8
{
	None,
	Hamming,
	Hann,
	Blackman
};

// Default settings
namespace UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults
{
	// The AudioWidgets spectrogram's FFT analyzer: 4096 samples, a Blackman window, a new spectrum every 10 ms.
	constexpr EAudioToolkitSpectrumFFTSize FFTSize = EAudioToolkitSpectrumFFTSize::Max_4096;
	constexpr EAudioToolkitSpectrumWindowType WindowType = EAudioToolkitSpectrumWindowType::Blackman;
	constexpr float AnalysisPeriodMs = 10.0f;

	// Bounds of the analysis period, as in the Synesthesia FFT analyzer's settings.
	constexpr float MinAnalysisPeriodMs = 10.0f;
	constexpr float MaxAnalysisPeriodMs = 250.0f;

	// The AudioWidgets spectrogram analyzes with FFT by default; its spectrum analyzer with constant-Q.
	constexpr EAudioToolkitSpectrumAnalyzerType AnalyzerType = EAudioToolkitSpectrumAnalyzerType::FFT;

	// The AudioWidgets constant-Q setup: 8192 samples, 61 bands at 6 per octave, the highest at 20 kHz, bandwidth stretch 2.
	constexpr EAudioToolkitConstantQFFTSize ConstantQFFTSize = EAudioToolkitConstantQFFTSize::XXLarge_8192;
	constexpr int32 ConstantQNumBands = 61;
	constexpr float ConstantQNumBandsPerOctave = 6.0f;
	constexpr float ConstantQHighestFrequency = 20000.0f;
	constexpr float ConstantQBandWidthStretch = 2.0f;

	// Lowest constant-Q band center, in Hz; bands that would fall below it are dropped.
	constexpr float MinConstantQFrequency = 1.0f;

	// Every channel mixed down to mono.
	constexpr int32 ChannelIndex = INDEX_NONE;
}

namespace UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsUtils
{
	// The number of samples in an FFT of the given size.
	inline int32 GetNumFFTSamples(const EAudioToolkitSpectrumFFTSize InFFTSize)
	{
		switch (InFFTSize)
		{
		case EAudioToolkitSpectrumFFTSize::Min_64:
			return 64;

		case EAudioToolkitSpectrumFFTSize::Small_256:
			return 256;

		case EAudioToolkitSpectrumFFTSize::Medium_512:
			return 512;

		case EAudioToolkitSpectrumFFTSize::Large_1024:
			return 1024;

		case EAudioToolkitSpectrumFFTSize::VeryLarge_2048:
			return 2048;

		default:
			return 4096;
		}
	}

	// The number of samples in a constant-Q analysis of the given size: 64 doubled once per step.
	inline int32 GetNumConstantQFFTSamples(const EAudioToolkitConstantQFFTSize InFFTSize)
	{
		return 64 << FMath::Clamp(static_cast<int32>(InFFTSize), 0, static_cast<int32>(EAudioToolkitConstantQFFTSize::Max_16384));
	}
}

// How the spectrum data provider turns samples into spectrum frames.
USTRUCT(BlueprintType)
struct FAudioToolkitSpectrumDataProviderSettings
{
	GENERATED_BODY()

	// FFT bins spaced evenly in Hz, or constant-Q bands spaced evenly in log frequency.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis")
	EAudioToolkitSpectrumAnalyzerType AnalyzerType = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::AnalyzerType;

	// Number of samples in each FFT (FFT analyzer).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis", meta = (DisplayName = "FFT Size (FFT Analyzer)", EditCondition = "AnalyzerType == EAudioToolkitSpectrumAnalyzerType::FFT", EditConditionHides))
	EAudioToolkitSpectrumFFTSize FFTSize = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::FFTSize;

	// Number of samples in each analysis (CQT analyzer).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis", meta = (DisplayName = "FFT Size (CQT Analyzer)", EditCondition = "AnalyzerType == EAudioToolkitSpectrumAnalyzerType::CQT", EditConditionHides))
	EAudioToolkitConstantQFFTSize ConstantQFFTSize = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::ConstantQFFTSize;

	// Window applied before each analysis.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis")
	EAudioToolkitSpectrumWindowType WindowType = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::WindowType;

	// Time between two spectrum frames, in milliseconds.
	// A frame starts every period and analyzes the FFT size of samples from its start.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis", meta = (ClampMin = "10.0", ClampMax = "250.0"))
	float AnalysisPeriodMs = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::AnalysisPeriodMs;

	// Channel to analyze, counted from 0; a negative value mixes every channel down to mono.
	// Audio without that channel gives no frames.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis", meta = (ClampMin = "-1"))
	int32 ChannelIndex = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::ChannelIndex;

	// Number of constant-Q bands (CQT analyzer).
	// Capped so the lowest band stays at or above 1 Hz.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis|Constant-Q", meta = (ClampMin = "1", ClampMax = "256", EditCondition = "AnalyzerType == EAudioToolkitSpectrumAnalyzerType::CQT", EditConditionHides))
	int32 ConstantQNumBands = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::ConstantQNumBands;

	// Constant-Q bands per octave (CQT analyzer).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis|Constant-Q", meta = (ClampMin = "1.0", ClampMax = "48.0", EditCondition = "AnalyzerType == EAudioToolkitSpectrumAnalyzerType::CQT", EditConditionHides))
	float ConstantQNumBandsPerOctave = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::ConstantQNumBandsPerOctave;

	// Center frequency of the highest constant-Q band, in Hz; the lower bands follow from the band count and spacing (CQT analyzer).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis|Constant-Q", meta = (ClampMin = "20.0", ClampMax = "48000.0", EditCondition = "AnalyzerType == EAudioToolkitSpectrumAnalyzerType::CQT", EditConditionHides))
	float ConstantQHighestFrequency = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::ConstantQHighestFrequency;

	// Widens each constant-Q band so neighbouring bands overlap more (CQT analyzer).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Analysis|Constant-Q", meta = (ClampMin = "0.1", ClampMax = "10.0", EditCondition = "AnalyzerType == EAudioToolkitSpectrumAnalyzerType::CQT", EditConditionHides))
	float ConstantQBandWidthStretch = UE::Audio::WidgetToolkit::SpectrumDataProviderSettingsDefaults::ConstantQBandWidthStretch;

	bool operator==(const FAudioToolkitSpectrumDataProviderSettings& InOther) const = default;
};
