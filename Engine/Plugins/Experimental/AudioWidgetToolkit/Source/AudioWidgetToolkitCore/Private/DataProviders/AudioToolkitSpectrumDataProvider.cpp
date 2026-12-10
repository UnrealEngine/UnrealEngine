// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitSpectrumDataProvider.h"

#include "AudioWidgetToolkitCoreLog.h"
#include "DSP/AudioFFT.h"
#include "DSP/ConstantQAnalyzer.h"
#include "DSP/FFTAlgorithm.h"
#include "DSP/FloatArrayMath.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitSpectrumDataProviderPrivate
	{
		::Audio::EWindowType ToAudioWindowType(const EAudioToolkitSpectrumWindowType InWindowType)
		{
			switch (InWindowType)
			{
			case EAudioToolkitSpectrumWindowType::None:
				return ::Audio::EWindowType::None;

			case EAudioToolkitSpectrumWindowType::Hamming:
				return ::Audio::EWindowType::Hamming;

			case EAudioToolkitSpectrumWindowType::Hann:
				return ::Audio::EWindowType::Hann;

			default:
				return ::Audio::EWindowType::Blackman;
			}
		}

		// The factor that turns the transform's power into an unscaled FFT's power, as the AudioWidgets FFT analyzer does.
		float GetFFTPowerScale(const ::Audio::EFFTScaling InScaling, const int32 InFFTSize)
		{
			const float FFTSize = static_cast<float>(InFFTSize);

			switch (InScaling)
			{
			case ::Audio::EFFTScaling::MultipliedByFFTSize:
				return 1.0f / (FFTSize * FFTSize);

			case ::Audio::EFFTScaling::MultipliedBySqrtFFTSize:
				return 1.0f / FFTSize;

			case ::Audio::EFFTScaling::DividedByFFTSize:
				return FFTSize * FFTSize;

			case ::Audio::EFFTScaling::DividedBySqrtFFTSize:
				return FFTSize;

			default:
				return 1.0f;
			}
		}

		// The analysis period in samples, worked out in double.
		// In float, 10 ms at 48 kHz comes to 480.00003 and would round up to 481.
		double GetPeriodInSamples(const float InPeriodMs, const uint32 InSampleRate)
		{
			return static_cast<double>(InPeriodMs) * static_cast<double>(InSampleRate) / 1000.0;
		}

		// The power gain that undoes the window, as the AudioWidgets spectrum analyzer computes it.
		// It is the mean square of DC over the mean square of DC through the window, built as the analyzers build it.
		float GetWindowPowerGain(const ::Audio::EWindowType InWindowType, const int32 InNumSamples)
		{
			::Audio::FAlignedFloatBuffer Samples;
			Samples.Init(1.0f, InNumSamples);

			::Audio::FWindow Window(InWindowType, InNumSamples, 1, false);
			Window.ApplyToBuffer(Samples.GetData());

			float WindowedMeanSquare = 1.0f;
			::Audio::ArrayMeanSquared(Samples, WindowedMeanSquare);

			return WindowedMeanSquare > 0.0f ? 1.0f / WindowedMeanSquare : 1.0f;
		}
	}

	FAudioToolkitSpectrumDataProvider::FAudioToolkitSpectrumDataProvider() = default;

	FAudioToolkitSpectrumDataProvider::FAudioToolkitSpectrumDataProvider(const FAudioToolkitSpectrumDataProviderSettings& InSettings)
		: Settings(InSettings)
	{
	}

	FAudioToolkitSpectrumDataProvider::~FAudioToolkitSpectrumDataProvider()
	{
		// Each inbox reads an empty frame after its queued frames, so frames from another provider never follow them directly.
		for (const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& Entry : Receivers)
		{
			const TSharedPtr<IAudioDataReceiver<FAudioToolkitSpectrumFrame>> PinnedReceiver = Entry.Receiver.Pin();

			if (PinnedReceiver.IsValid() && Entry.IsDeferredReceiver())
			{
				Entry.Inbox->ClearStream();
			}
		}
	}

	void FAudioToolkitSpectrumDataProvider::SetSettings(const FAudioToolkitSpectrumDataProviderSettings& InSettings)
	{
		if (InSettings == Settings)
		{
			return;
		}

		Settings = InSettings;

		Reset();
	}

	void FAudioToolkitSpectrumDataProvider::Reset()
	{
		StartOver();
		PublishEmptyFrame();
	}

	void FAudioToolkitSpectrumDataProvider::SetData(const FAudioToolkitFixedSampledSequenceView& InData)
	{
		// An empty view: the stream started over or ended.
		if (InData.SampleData.IsEmpty() || InData.NumDimensions == 0 || InData.SampleRate == 0)
		{
			Reset();
			return;
		}

		const bool bFormatChanged = InData.SampleRate != SampleRate || InData.NumDimensions != NumChannels;

		if (bFormatChanged)
		{
			Reset();

			SampleRate = InData.SampleRate;
			NumChannels = InData.NumDimensions;
		}

		if (Settings.ChannelIndex >= static_cast<int32>(NumChannels))
		{
			// Logged once for each channel index and channel count, however often the analysis starts over.
			if (WarnedChannelIndex != Settings.ChannelIndex || WarnedNumChannels != NumChannels)
			{
				WarnedChannelIndex = Settings.ChannelIndex;
				WarnedNumChannels = NumChannels;

				UE_LOGF(LogAudioWidgetToolkitCore, Warning, "The spectrum provider analyzes channel %d, but the audio has %u channels; it sends no frames.", Settings.ChannelIndex, NumChannels);
			}

			return;
		}

		if (!FFT.IsValid() && !ConstantQAnalyzer.IsValid())
		{
			CreateAnalyzer();
		}

		AppendMono(InData);
		AnalyzePendingFrames();
	}

	void FAudioToolkitSpectrumDataProvider::StartOver()
	{
		FFT.Reset();
		Window.Reset();
		WindowedSamples.Reset();
		ComplexSpectrum.Reset();
		FFTPowerScale = 1.0f;
		ConstantQAnalyzer.Reset();
		CenterFrequencies.Reset();

		SampleRate = 0;
		NumChannels = 0;
		NumWindowSamples = 0;
		NumHopFrames = 0;
		TimestampOffsetSeconds = 0.0;
		WindowPowerGain = 1.0f;
		bLogSpacedFrequencies = false;

		PendingSamples.Reset();
		PendingStartIndex = 0;
		NextFrameStartIndex = 0;
		++AnalysisPassSerial;
	}

	void FAudioToolkitSpectrumDataProvider::CreateAnalyzer()
	{
		if (Settings.AnalyzerType == EAudioToolkitSpectrumAnalyzerType::CQT)
		{
			CreateConstantQAnalyzer();
		}
		else
		{
			CreateFFTAnalyzer();
		}
	}

	void FAudioToolkitSpectrumDataProvider::CreateFFTAnalyzer()
	{
		using namespace AudioToolkitSpectrumDataProviderPrivate;

		NumWindowSamples = SpectrumDataProviderSettingsUtils::GetNumFFTSamples(Settings.FFTSize);

		// As the AudioWidgets FFT analyzer: the period rounded up to whole samples, at least one.
		// Frames are timed by their first sample.
		const float AnalysisPeriodMs = FMath::Clamp(Settings.AnalysisPeriodMs, SpectrumDataProviderSettingsDefaults::MinAnalysisPeriodMs, SpectrumDataProviderSettingsDefaults::MaxAnalysisPeriodMs);
		NumHopFrames = FMath::Max(1, FMath::CeilToInt(GetPeriodInSamples(AnalysisPeriodMs, SampleRate)));
		TimestampOffsetSeconds = 0.0;
		bLogSpacedFrequencies = false;

		// The provider cuts the frames and transforms each one itself, as the AudioWidgets FFT analyzer does.
		// Each frame's spectrum is the one for that frame's samples, in the same call.
		::Audio::FFFTSettings FFTSettings;
		FFTSettings.Log2Size = FMath::CountTrailingZeros(static_cast<uint32>(NumWindowSamples));
		FFTSettings.bArrays128BitAligned = true;
		FFTSettings.bEnableHardwareAcceleration = true;

		FFT = ::Audio::FFFTFactory::NewFFTAlgorithm(FFTSettings);

		if (!ensureMsgf(FFT.IsValid(), TEXT("No FFT algorithm supports %d samples; the spectrum provider sends no frames."), NumWindowSamples))
		{
			return;
		}

		Window = MakeUnique<::Audio::FWindow>(ToAudioWindowType(Settings.WindowType), NumWindowSamples, 1, false);
		WindowedSamples.SetNumUninitialized(FFT->NumInputFloats());
		ComplexSpectrum.SetNumUninitialized(FFT->NumOutputFloats());
		FFTPowerScale = GetFFTPowerScale(FFT->ForwardScaling(), NumWindowSamples);
		WindowPowerGain = GetWindowPowerGain(ToAudioWindowType(Settings.WindowType), NumWindowSamples);

		// The bins from 0 Hz to Nyquist.
		const int32 NumBins = NumWindowSamples / 2 + 1;
		const float BinSpacingHz = static_cast<float>(SampleRate) / static_cast<float>(NumWindowSamples);

		TArray<float> Frequencies;
		Frequencies.SetNumUninitialized(NumBins);

		for (int32 Bin = 0; Bin < NumBins; ++Bin)
		{
			Frequencies[Bin] = static_cast<float>(Bin) * BinSpacingHz;
		}

		CenterFrequencies = MakeShared<const TArray<float>>(MoveTemp(Frequencies));
	}

	void FAudioToolkitSpectrumDataProvider::CreateConstantQAnalyzer()
	{
		using namespace AudioToolkitSpectrumDataProviderPrivate;

		NumWindowSamples = SpectrumDataProviderSettingsUtils::GetNumConstantQFFTSamples(Settings.ConstantQFFTSize);

		// As the AudioWidgets constant-Q analyzer: the period rounded to the nearest sample, at least one.
		// Frames are timed by their middle sample.
		const float AnalysisPeriodMs = FMath::Clamp(Settings.AnalysisPeriodMs, SpectrumDataProviderSettingsDefaults::MinAnalysisPeriodMs, SpectrumDataProviderSettingsDefaults::MaxAnalysisPeriodMs);
		NumHopFrames = FMath::Max(1, FMath::RoundToInt(AnalysisPeriodMs * 0.001f * static_cast<float>(SampleRate)));
		TimestampOffsetSeconds = 0.5 * static_cast<double>(NumWindowSamples) / static_cast<double>(SampleRate);
		bLogSpacedFrequencies = true;

		const float NumBandsPerOctave = FMath::Clamp(Settings.ConstantQNumBandsPerOctave, 1.0f, 48.0f);
		const double HighestFrequency = FMath::Max(Settings.ConstantQHighestFrequency, SpectrumDataProviderSettingsDefaults::MinConstantQFrequency);

		// The bands that fit between the highest frequency and the lowest allowed one.
		const double NumOctavesAboveMin = FMath::Log2(HighestFrequency / SpectrumDataProviderSettingsDefaults::MinConstantQFrequency);
		const int32 MaxNumBands = 1 + FMath::FloorToInt32(NumOctavesAboveMin * NumBandsPerOctave + UE_KINDA_SMALL_NUMBER);
		const int32 NumBands = FMath::Clamp(Settings.ConstantQNumBands, 1, FMath::Min(256, MaxNumBands));

		// The highest band sits at the highest frequency, and each band below it one band step lower.
		const float LowestFrequency = static_cast<float>(HighestFrequency * FMath::Pow(0.5, static_cast<double>(NumBands - 1) / NumBandsPerOctave));

		::Audio::FConstantQAnalyzerSettings AnalyzerSettings;
		AnalyzerSettings.FFTSize = NumWindowSamples;
		AnalyzerSettings.WindowType = ToAudioWindowType(Settings.WindowType);
		AnalyzerSettings.SpectrumType = ::Audio::ESpectrumType::PowerSpectrum;
		AnalyzerSettings.Scaling = ::Audio::EConstantQScaling::Linear;
		AnalyzerSettings.NumBands = NumBands;
		AnalyzerSettings.NumBandsPerOctave = NumBandsPerOctave;
		AnalyzerSettings.KernelLowestCenterFreq = LowestFrequency;
		AnalyzerSettings.BandWidthStretch = FMath::Max(Settings.ConstantQBandWidthStretch, 0.1f);
		AnalyzerSettings.Normalization = ::Audio::EPseudoConstantQNormalization::EqualEnergy;

		ConstantQAnalyzer = MakeUnique<::Audio::FConstantQAnalyzer>(AnalyzerSettings, static_cast<float>(SampleRate));
		WindowPowerGain = GetWindowPowerGain(AnalyzerSettings.WindowType, NumWindowSamples);

		// As the AudioWidgets constant-Q analyzer reports them: the lowest band, then one band step up each.
		const float BandStep = FMath::Pow(2.0f, 1.0f / NumBandsPerOctave);

		TArray<float> Frequencies;
		Frequencies.SetNumUninitialized(NumBands);

		float Frequency = LowestFrequency;

		for (int32 Band = 0; Band < NumBands; ++Band)
		{
			Frequencies[Band] = Frequency;
			Frequency *= BandStep;
		}

		CenterFrequencies = MakeShared<const TArray<float>>(MoveTemp(Frequencies));
	}

	bool FAudioToolkitSpectrumDataProvider::AnalyzeWindow(const float* InWindow)
	{
		if (ConstantQAnalyzer.IsValid())
		{
			ConstantQAnalyzer->CalculateCQT(InWindow, FrameValues);
			return true;
		}

		if (!FFT.IsValid() || !Window.IsValid())
		{
			return false;
		}

		FMemory::Memcpy(WindowedSamples.GetData(), InWindow, NumWindowSamples * sizeof(float));
		Window->ApplyToBuffer(WindowedSamples.GetData());

		FFT->ForwardRealToComplex(WindowedSamples.GetData(), ComplexSpectrum.GetData());

		FrameValues.SetNumUninitialized(ComplexSpectrum.Num() / 2);
		::Audio::ArrayComplexToPower(ComplexSpectrum, FrameValues);
		::Audio::ArrayMultiplyByConstantInPlace(FrameValues, FFTPowerScale);

		return true;
	}

	void FAudioToolkitSpectrumDataProvider::AppendMono(const FAudioToolkitFixedSampledSequenceView& InData)
	{
		const int32 NumFrames = InData.SampleData.Num() / static_cast<int32>(NumChannels);
		const int32 FirstNewIndex = PendingSamples.Num();

		PendingSamples.AddUninitialized(NumFrames);

		if (NumChannels == 1)
		{
			FMemory::Memcpy(&PendingSamples[FirstNewIndex], InData.SampleData.GetData(), NumFrames * sizeof(float));
			return;
		}

		if (Settings.ChannelIndex >= 0)
		{
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				PendingSamples[FirstNewIndex + Frame] = InData.SampleData[Frame * NumChannels + Settings.ChannelIndex];
			}

			return;
		}

		// Equal power sum, assuming incoherent channels, as the AudioWidgets analyzers mix down.
		const float Scale = 1.0f / FMath::Sqrt(static_cast<float>(NumChannels));

		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			float Sum = 0.0f;

			for (uint32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				Sum += InData.SampleData[Frame * NumChannels + Channel];
			}

			PendingSamples[FirstNewIndex + Frame] = Sum * Scale;
		}
	}

	void FAudioToolkitSpectrumDataProvider::AnalyzePendingFrames()
	{
		if (NumWindowSamples <= 0)
		{
			return;
		}

		// A receiver can reset the provider or send it samples from inside Publish; that pass then owns the analysis state.
		const uint32 PassSerial = ++AnalysisPassSerial;
		const int64 PendingEndIndex = PendingStartIndex + PendingSamples.Num();

		while (NextFrameStartIndex + NumWindowSamples <= PendingEndIndex)
		{
			const int64 FrameStartIndex = NextFrameStartIndex;
			NextFrameStartIndex += NumHopFrames;

			if (!AnalyzeWindow(&PendingSamples[static_cast<int32>(FrameStartIndex - PendingStartIndex)]))
			{
				continue;
			}

			LatestFrame.PowerValues = FrameValues;
			LatestFrame.CenterFrequencies = CenterFrequencies;
			LatestFrame.bLogSpacedFrequencies = bLogSpacedFrequencies;
			LatestFrame.TimestampSeconds = static_cast<double>(FrameStartIndex) / static_cast<double>(SampleRate) + TimestampOffsetSeconds;
			LatestFrame.SampleRate = SampleRate;
			LatestFrame.WindowPowerGain = WindowPowerGain;

			Publish();

			if (AnalysisPassSerial != PassSerial)
			{
				return;
			}
		}

		// Samples before the next frame's start are dropped.
		// When the period is longer than the FFT, samples between frames are skipped as they arrive.
		const int32 NumConsumed = static_cast<int32>(FMath::Clamp<int64>(NextFrameStartIndex - PendingStartIndex, 0, PendingSamples.Num()));

		if (NumConsumed > 0)
		{
			PendingSamples.RemoveAt(0, NumConsumed, EAllowShrinking::No);
			PendingStartIndex += NumConsumed;
		}
	}

	void FAudioToolkitSpectrumDataProvider::PublishEmptyFrame()
	{
		if (LatestFrame.IsEmpty())
		{
			return;
		}

		LatestFrame = FAudioToolkitSpectrumFrame();

		Publish();
	}

	void FAudioToolkitSpectrumDataProvider::Publish()
	{
		bool bHasInlineReceiver = false;

		// Inboxes first: storing a frame never calls back into the provider, so every inbox gets every frame in order.
		ForEachLiveReceiver([this, &bHasInlineReceiver](IAudioDataReceiver<FAudioToolkitSpectrumFrame>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& InEntry)
		{
			if (!InEntry.IsDeferredReceiver())
			{
				bHasInlineReceiver = true;

				return;
			}

			DeliverToReceiver(InReceiver, InEntry, LatestFrame);
		});

		if (!bHasInlineReceiver)
		{
			return;
		}

		const uint32 PublishSerial = ++NumPublishes;

		// Inline receivers get a copy, so a receiver that resets or feeds the provider inside SetData keeps the frame it was given.
		const FAudioToolkitSpectrumFrame Frame = LatestFrame;

		ForEachLiveReceiver([this, PublishSerial, &Frame](IAudioDataReceiver<FAudioToolkitSpectrumFrame>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& InEntry)
		{
			// Inboxes were served above, and a receiver that published a newer frame inside this pass reached every receiver.
			if (InEntry.IsDeferredReceiver() || NumPublishes != PublishSerial)
			{
				return;
			}

			DeliverToReceiver(InReceiver, InEntry, Frame);
		});
	}

	void FAudioToolkitSpectrumDataProvider::OnReceiverRemoving(IAudioDataReceiver<FAudioToolkitSpectrumFrame>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& InEntry)
	{
		// A removed inbox reads an empty frame after its queued frames, so frames from another provider never follow them directly.
		if (InEntry.IsDeferredReceiver())
		{
			InEntry.Inbox->ClearStream();
		}

		TAudioDataValueProviderBase<FAudioToolkitSpectrumFrame>::OnReceiverRemoving(InReceiver, InEntry);
	}
}
