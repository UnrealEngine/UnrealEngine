// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioToolkitTestProvidersAndReceivers.h"
#include "DataProviders/AudioToolkitSamplesDataProvider.h"
#include "DataProviders/AudioToolkitSpectrumAnalysisWorker.h"
#include "DataProviders/AudioToolkitSpectrumDataProvider.h"
#include "DSP/AudioFFT.h"
#include "DSP/FloatArrayMath.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace AudioToolkitSpectrumDataProviderTestsPrivate
{
	using namespace UE::Audio::WidgetToolkit;

	constexpr uint32 SampleRate = 48000;

	// A 10 ms period at 48 kHz.
	constexpr int32 HopFrames = 480;

	// Keeps a copy of every frame it is sent.
	class FFrameCollector : public IAudioDataReceiver<FAudioToolkitSpectrumFrame>
	{
	public:
		virtual void SetData(const FAudioToolkitSpectrumFrame& InData) override
		{
			Frames.Add(InData);
		}

		TArray<FAudioToolkitSpectrumFrame> Frames;
	};

	// Keeps a copy of every frame it reads from its inbox.
	class FCrossThreadFrameCollector : public TAudioThreadSafeDataReceiver<FAudioToolkitSpectrumFrame>
	{
	public:
		virtual void SetData(const FAudioToolkitSpectrumFrame& InData) override
		{
			Frames.Add(InData);
		}

		// Reads the inbox until it holds nothing new.
		void ReadAll()
		{
			while (ReadLatestFromInbox())
			{
			}
		}

		TArray<FAudioToolkitSpectrumFrame> Frames;
	};

	TArray<float> MakeSine(const int32 InNumFrames, const uint32 InNumChannels, const float InFrequency, const float InAmplitude, const uint32 InSampleRate = SampleRate)
	{
		TArray<float> Samples;
		Samples.SetNumUninitialized(InNumFrames * InNumChannels);

		for (int32 Frame = 0; Frame < InNumFrames; ++Frame)
		{
			const float Value = InAmplitude * FMath::Sin(UE_TWO_PI * InFrequency * static_cast<float>(Frame) / static_cast<float>(InSampleRate));

			for (uint32 Channel = 0; Channel < InNumChannels; ++Channel)
			{
				Samples[Frame * InNumChannels + Channel] = Value;
			}
		}

		return Samples;
	}

	FAudioToolkitFixedSampledSequenceView MakeView(TConstArrayView<float> InSamples, const uint32 InNumChannels, const uint32 InSampleRate = SampleRate)
	{
		return FAudioToolkitFixedSampledSequenceView{ .SampleData = InSamples, .NumDimensions = InNumChannels, .SampleRate = InSampleRate };
	}

	// Feeds InSamples in consecutive chunks of the given sizes, the last size repeating until the samples run out.
	void FeedInChunks(FAudioToolkitSpectrumDataProvider& InProvider, TConstArrayView<float> InSamples, const uint32 InNumChannels, TConstArrayView<int32> InChunkFrames)
	{
		const int32 NumFrames = InSamples.Num() / static_cast<int32>(InNumChannels);
		int32 Frame = 0;
		int32 ChunkIndex = 0;

		while (Frame < NumFrames)
		{
			const int32 ChunkFrames = FMath::Min(InChunkFrames[FMath::Min(ChunkIndex, InChunkFrames.Num() - 1)], NumFrames - Frame);

			InProvider.SetData(MakeView(InSamples.Slice(Frame * InNumChannels, ChunkFrames * InNumChannels), InNumChannels));

			Frame += ChunkFrames;
			++ChunkIndex;
		}
	}

	// Frames a read of InNumFrames samples completes: one each period, once the first FFT size of samples is in.
	int32 GetExpectedNumFrames(const int32 InNumFrames, const int32 InFFTSize, const int32 InHopFrames)
	{
		return InNumFrames < InFFTSize ? 0 : (InNumFrames - InFFTSize) / InHopFrames + 1;
	}

	// The power the analyzer gives a sine centered on a bin.
	// It is half the amplitude times the window's sum, squared, over the FFT size (the SignalProcessing FFT's scaling).
	float GetExpectedBinPower(const float InAmplitude, const int32 InFFTSize, const ::Audio::EWindowType InWindowType)
	{
		TArray<float> Window;
		Window.Init(1.0f, InFFTSize);

		::Audio::FWindow(InWindowType, InFFTSize, 1, false).ApplyToBuffer(Window.GetData());

		float WindowSum = 0.0f;

		for (const float Value : Window)
		{
			WindowSum += Value;
		}

		const float BinMagnitude = 0.5f * InAmplitude * WindowSum;

		return BinMagnitude * BinMagnitude / static_cast<float>(InFFTSize);
	}

	int32 FindPeakBin(const FAudioToolkitSpectrumFrame& InFrame)
	{
		int32 PeakBin = 0;

		for (int32 Bin = 1; Bin < InFrame.PowerValues.Num(); ++Bin)
		{
			if (InFrame.PowerValues[Bin] > InFrame.PowerValues[PeakBin])
			{
				PeakBin = Bin;
			}
		}

		return PeakBin;
	}
}

// A sine centered on a bin lands in that bin, at the power its amplitude and the window give.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderSineTest, "AudioWidgetToolkit.SpectrumDataProvider.Sine", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderSineTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr int32 FFTSize = 4096;
	constexpr int32 SineBin = 128;
	const float SineFrequency = static_cast<float>(SineBin) * static_cast<float>(SampleRate) / static_cast<float>(FFTSize);
	constexpr float Amplitude = 0.5f;

	FAudioToolkitSpectrumDataProvider Provider;
	const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
	Provider.AddReceiver(Collector);

	const TArray<float> Samples = MakeSine(FFTSize, 1, SineFrequency, Amplitude);
	Provider.SetData(MakeView(Samples, 1));

	if (!TestEqual(TEXT("One FFT size of samples makes one frame"), Collector->Frames.Num(), 1))
	{
		return false;
	}

	const FAudioToolkitSpectrumFrame& Frame = Collector->Frames[0];

	if (!TestEqual(TEXT("A value per bin from 0 Hz to Nyquist"), Frame.PowerValues.Num(), FFTSize / 2 + 1))
	{
		return false;
	}

	TestTrue(TEXT("A center frequency per value"), Frame.CenterFrequencies.IsValid() && Frame.CenterFrequencies->Num() == Frame.PowerValues.Num());
	TestEqual(TEXT("Bins are spaced by the sample rate over the FFT size"), Frame.GetMaxFrequency(), 0.5f * static_cast<float>(SampleRate));
	TestFalse(TEXT("FFT bins are spaced evenly in Hz"), Frame.bLogSpacedFrequencies);
	TestEqual(TEXT("The sine lands in its bin"), FindPeakBin(Frame), SineBin);

	const float ExpectedPower = GetExpectedBinPower(Amplitude, FFTSize, ::Audio::EWindowType::Blackman);
	TestEqual(TEXT("The sine's bin holds the power its amplitude and the Blackman window give"), Frame.PowerValues[SineBin], ExpectedPower, ExpectedPower * 1.0e-3f);

	return true;
}

// Frames start every analysis period, once the first FFT size of samples is in, and are timed by their first sample.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderFramingTest, "AudioWidgetToolkit.SpectrumDataProvider.Framing", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderFramingTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr int32 FFTSize = 4096;

	FAudioToolkitSpectrumDataProvider Provider;
	const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
	Provider.AddReceiver(Collector);

	// Short of a full FFT: nothing yet.
	const TArray<float> Samples = MakeSine(SampleRate, 1, 440.0f, 0.5f);
	Provider.SetData(MakeView(TConstArrayView<float>(Samples).Left(FFTSize - 1), 1));
	TestEqual(TEXT("No frame before a full FFT of samples"), Collector->Frames.Num(), 0);

	// The rest of one second, in one read longer than the analyzer's own input queue.
	Provider.SetData(MakeView(TConstArrayView<float>(Samples).RightChop(FFTSize - 1), 1));

	const int32 ExpectedNumFrames = GetExpectedNumFrames(SampleRate, FFTSize, HopFrames);
	if (!TestEqual(TEXT("Every frame the read completes, none lost"), Collector->Frames.Num(), ExpectedNumFrames))
	{
		return false;
	}

	for (int32 Index = 0; Index < Collector->Frames.Num(); ++Index)
	{
		const double ExpectedTimestamp = static_cast<double>(Index * HopFrames) / static_cast<double>(SampleRate);

		if (!TestEqual(FString::Printf(TEXT("Frame %d is timed by its first sample"), Index), Collector->Frames[Index].TimestampSeconds, ExpectedTimestamp, 1.0e-9))
		{
			break;
		}
	}

	return true;
}

// The same audio in reads of any size gives the same frames.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderChunkingTest, "AudioWidgetToolkit.SpectrumDataProvider.Chunking", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderChunkingTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr uint32 NumChannels = 2;
	const TArray<float> Samples = MakeSine(SampleRate / 2, NumChannels, 1000.0f, 0.25f);

	FAudioToolkitSpectrumDataProvider WholeProvider;
	const TSharedRef<FFrameCollector> WholeCollector = MakeShared<FFrameCollector>();
	WholeProvider.AddReceiver(WholeCollector);
	WholeProvider.SetData(MakeView(Samples, NumChannels));

	FAudioToolkitSpectrumDataProvider ChunkedProvider;
	const TSharedRef<FFrameCollector> ChunkedCollector = MakeShared<FFrameCollector>();
	ChunkedProvider.AddReceiver(ChunkedCollector);

	const int32 ChunkFrames[] = { 1, 7, 479, 481, 4096, 5000, 333 };
	FeedInChunks(ChunkedProvider, Samples, NumChannels, ChunkFrames);

	constexpr int32 FFTSize = 4096;
	if (!TestEqual(TEXT("Every frame the whole read completes"), WholeCollector->Frames.Num(), GetExpectedNumFrames(SampleRate / 2, FFTSize, HopFrames)))
	{
		return false;
	}

	if (!TestEqual(TEXT("Same number of frames"), ChunkedCollector->Frames.Num(), WholeCollector->Frames.Num()))
	{
		return false;
	}

	for (int32 Index = 0; Index < WholeCollector->Frames.Num(); ++Index)
	{
		const FAudioToolkitSpectrumFrame& Whole = WholeCollector->Frames[Index];
		const FAudioToolkitSpectrumFrame& Chunked = ChunkedCollector->Frames[Index];

		const bool bSameTime = Whole.TimestampSeconds == Chunked.TimestampSeconds;
		const bool bSameValues = Whole.PowerValues == Chunked.PowerValues;

		if (!TestTrue(FString::Printf(TEXT("Frame %d is the same in chunks"), Index), bSameTime && bSameValues))
		{
			break;
		}
	}

	return true;
}

// Channels are summed and scaled by 1 / sqrt(channel count): two equal channels read twice the power of one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderDownmixTest, "AudioWidgetToolkit.SpectrumDataProvider.Downmix", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderDownmixTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr int32 FFTSize = 4096;
	constexpr int32 SineBin = 64;
	const float SineFrequency = static_cast<float>(SineBin) * static_cast<float>(SampleRate) / static_cast<float>(FFTSize);

	const auto AnalyzeFirstFrame = [SineFrequency](const uint32 InNumChannels)
	{
		FAudioToolkitSpectrumDataProvider Provider;
		const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
		Provider.AddReceiver(Collector);

		const TArray<float> Samples = MakeSine(FFTSize, InNumChannels, SineFrequency, 0.5f);
		Provider.SetData(MakeView(Samples, InNumChannels));

		return !Collector->Frames.IsEmpty() && Collector->Frames[0].PowerValues.IsValidIndex(SineBin) ? Collector->Frames[0].PowerValues[SineBin] : 0.0f;
	};

	const float MonoPower = AnalyzeFirstFrame(1);
	const float StereoPower = AnalyzeFirstFrame(2);

	TestTrue(TEXT("Mono frame made"), MonoPower > 0.0f);
	TestEqual(TEXT("Two equal channels read twice the power"), StereoPower, 2.0f * MonoPower, 2.0f * MonoPower * 1.0e-4f);

	return true;
}

// A channel index analyzes that channel alone, unscaled.
// A channel the audio does not have gives no frames and logs a warning.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderChannelIndexTest, "AudioWidgetToolkit.SpectrumDataProvider.ChannelIndex", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderChannelIndexTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr int32 FFTSize = 4096;
	constexpr int32 LeftBin = 64;
	constexpr int32 RightBin = 256;
	const float BinSpacingHz = static_cast<float>(SampleRate) / static_cast<float>(FFTSize);

	// A different sine in each stereo channel.
	const TArray<float> Left = MakeSine(FFTSize, 1, LeftBin * BinSpacingHz, 0.5f);
	const TArray<float> Right = MakeSine(FFTSize, 1, RightBin * BinSpacingHz, 0.5f);
	TArray<float> Stereo;
	Stereo.SetNumUninitialized(2 * FFTSize);

	for (int32 Frame = 0; Frame < FFTSize; ++Frame)
	{
		Stereo[2 * Frame] = Left[Frame];
		Stereo[2 * Frame + 1] = Right[Frame];
	}

	// Returns the frames a provider on InChannelIndex makes from the stereo samples.
	const auto Analyze = [&Stereo](const int32 InChannelIndex)
	{
		FAudioToolkitSpectrumDataProviderSettings Settings;
		Settings.ChannelIndex = InChannelIndex;

		FAudioToolkitSpectrumDataProvider Provider(Settings);
		const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
		Provider.AddReceiver(Collector);

		Provider.SetData(MakeView(Stereo, 2));

		return Collector->Frames;
	};

	const TArray<FAudioToolkitSpectrumFrame> LeftFrames = Analyze(0);
	const TArray<FAudioToolkitSpectrumFrame> RightFrames = Analyze(1);

	if (TestEqual(TEXT("Channel 0 makes a frame"), LeftFrames.Num(), 1) && TestEqual(TEXT("Channel 0 has a value per bin"), LeftFrames[0].PowerValues.Num(), FFTSize / 2 + 1))
	{
		TestEqual(TEXT("Channel 0 holds the left sine"), FindPeakBin(LeftFrames[0]), LeftBin);

		const float ExpectedPower = GetExpectedBinPower(0.5f, FFTSize, ::Audio::EWindowType::Blackman);
		TestEqual(TEXT("Channel 0 is not scaled"), LeftFrames[0].PowerValues[LeftBin], ExpectedPower, ExpectedPower * 1.0e-3f);
	}

	if (TestEqual(TEXT("Channel 1 makes a frame"), RightFrames.Num(), 1))
	{
		TestEqual(TEXT("Channel 1 holds the right sine"), FindPeakBin(RightFrames[0]), RightBin);
	}

	AddExpectedMessage(TEXT("analyzes channel 2, but the audio has 2 channels"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestEqual(TEXT("A missing channel makes no frames"), Analyze(2).Num(), 0);

	return true;
}

// An empty view, a format change and a settings change start the analysis over.
// Each sends one empty frame, then frames of the new analysis timed from zero.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderResetTest, "AudioWidgetToolkit.SpectrumDataProvider.Reset", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderResetTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr int32 FFTSize = 4096;

	FAudioToolkitSpectrumDataProvider Provider;
	const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
	Provider.AddReceiver(Collector);

	const TArray<float> Samples48k = MakeSine(FFTSize + HopFrames, 1, 440.0f, 0.5f);
	Provider.SetData(MakeView(Samples48k, 1));
	TestEqual(TEXT("Two frames at 48 kHz"), Collector->Frames.Num(), 2);

	// Sample rate change.
	constexpr uint32 OtherSampleRate = 44100;
	const TArray<float> Samples44k = MakeSine(FFTSize, 1, 440.0f, 0.5f, OtherSampleRate);
	Provider.SetData(MakeView(Samples44k, 1, OtherSampleRate));

	if (TestEqual(TEXT("A sample rate change sends an empty frame, then a frame"), Collector->Frames.Num(), 4))
	{
		TestTrue(TEXT("Empty frame first"), Collector->Frames[2].IsEmpty());
		TestEqual(TEXT("The new frame is at the new rate"), Collector->Frames[3].SampleRate, OtherSampleRate);
		TestEqual(TEXT("The new frame's bins follow the new rate"), Collector->Frames[3].GetMaxFrequency(), 0.5f * static_cast<float>(OtherSampleRate));
		TestEqual(TEXT("The new analysis is timed from zero"), Collector->Frames[3].TimestampSeconds, 0.0);
	}

	// Channel count change.
	Collector->Frames.Reset();
	const TArray<float> StereoSamples = MakeSine(FFTSize, 2, 440.0f, 0.5f, OtherSampleRate);
	Provider.SetData(MakeView(StereoSamples, 2, OtherSampleRate));

	if (TestEqual(TEXT("A channel count change sends an empty frame, then a frame"), Collector->Frames.Num(), 2))
	{
		TestTrue(TEXT("Empty frame first"), Collector->Frames[0].IsEmpty());
		TestFalse(TEXT("Then a frame"), Collector->Frames[1].IsEmpty());
	}

	// Empty view: the stream started over or ended.
	// A second one sends nothing more.
	Collector->Frames.Reset();
	Provider.SetData(FAudioToolkitFixedSampledSequenceView());
	Provider.SetData(FAudioToolkitFixedSampledSequenceView());

	if (TestEqual(TEXT("An empty view sends one empty frame"), Collector->Frames.Num(), 1))
	{
		TestTrue(TEXT("The frame is empty"), Collector->Frames[0].IsEmpty());
	}

	// Settings change, partway into a frame: the samples before it are dropped.
	Collector->Frames.Reset();
	Provider.SetData(MakeView(TConstArrayView<float>(Samples48k).Left(FFTSize / 2), 1));

	FAudioToolkitSpectrumDataProviderSettings Settings;
	Settings.FFTSize = EAudioToolkitSpectrumFFTSize::Large_1024;
	Provider.SetSettings(Settings);

	TestEqual(TEXT("Nothing sent while no frame was made since the last empty one"), Collector->Frames.Num(), 0);

	Provider.SetData(MakeView(TConstArrayView<float>(Samples48k).Left(1024), 1));

	if (TestEqual(TEXT("One frame of the new size"), Collector->Frames.Num(), 1))
	{
		TestEqual(TEXT("A value per bin of the new size"), Collector->Frames[0].PowerValues.Num(), 1024 / 2 + 1);
		TestEqual(TEXT("Timed from zero"), Collector->Frames[0].TimestampSeconds, 0.0);
	}

	Provider.SetSettings(Settings);
	TestEqual(TEXT("The same settings again start nothing over"), Collector->Frames.Num(), 1);

	return true;
}

// A period longer than the FFT skips the samples between frames, and still starts a frame every period.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderLongPeriodTest, "AudioWidgetToolkit.SpectrumDataProvider.LongPeriod", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderLongPeriodTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	FAudioToolkitSpectrumDataProviderSettings Settings;
	Settings.FFTSize = EAudioToolkitSpectrumFFTSize::Min_64;
	Settings.AnalysisPeriodMs = 250.0f;

	constexpr int32 FFTSize = 64;
	constexpr int32 LongHopFrames = 12000;

	FAudioToolkitSpectrumDataProvider Provider(Settings);
	const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
	Provider.AddReceiver(Collector);

	const TArray<float> Samples = MakeSine(SampleRate, 1, 1000.0f, 0.5f);

	const int32 ChunkFrames[] = { 480 };
	FeedInChunks(Provider, Samples, 1, ChunkFrames);

	if (!TestEqual(TEXT("A frame every 250 ms"), Collector->Frames.Num(), GetExpectedNumFrames(SampleRate, FFTSize, LongHopFrames)))
	{
		return false;
	}

	TestEqual(TEXT("The last frame starts at 750 ms"), Collector->Frames.Last().TimestampSeconds, 0.75, 1.0e-9);

	return true;
}

// Constant-Q, set up as the AudioWidgets analyzers: 61 log-spaced bands up to 20 kHz, frames timed by their middle sample.
// A sine at a band's center frequency lands in that band.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderConstantQTest, "AudioWidgetToolkit.SpectrumDataProvider.ConstantQ", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderConstantQTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	FAudioToolkitSpectrumDataProviderSettings Settings;
	Settings.AnalyzerType = EAudioToolkitSpectrumAnalyzerType::CQT;

	constexpr int32 WindowSize = 8192;
	constexpr int32 NumBands = 61;
	constexpr int32 SineBand = 40;

	const float LowestFrequency = 20000.0f * FMath::Pow(0.5f, static_cast<float>(NumBands - 1) / 6.0f);
	const float SineFrequency = LowestFrequency * FMath::Pow(2.0f, static_cast<float>(SineBand) / 6.0f);

	FAudioToolkitSpectrumDataProvider Provider(Settings);
	const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
	Provider.AddReceiver(Collector);

	const TArray<float> Samples = MakeSine(WindowSize + HopFrames, 2, SineFrequency, 0.5f);
	Provider.SetData(MakeView(Samples, 2));

	if (!TestEqual(TEXT("A frame per period once a full window is in"), Collector->Frames.Num(), 2))
	{
		return false;
	}

	const FAudioToolkitSpectrumFrame& Frame = Collector->Frames[0];

	TestEqual(TEXT("A value per band"), Frame.PowerValues.Num(), NumBands);
	TestTrue(TEXT("Bands are spaced evenly in log frequency"), Frame.bLogSpacedFrequencies);
	TestEqual(TEXT("The lowest band is 10 octaves under 20 kHz"), Frame.GetMinFrequency(), LowestFrequency, 0.01f);
	TestEqual(TEXT("The highest band is at 20 kHz"), Frame.GetMaxFrequency(), 20000.0f, 1.0f);
	TestEqual(TEXT("The sine lands in its band"), FindPeakBin(Frame), SineBand);

	TestEqual(TEXT("The first frame is timed by its middle sample"), Collector->Frames[0].TimestampSeconds, 0.5 * WindowSize / static_cast<double>(SampleRate), 1.0e-9);
	TestEqual(TEXT("The next frame one period later"), Collector->Frames[1].TimestampSeconds, (HopFrames + 0.5 * WindowSize) / static_cast<double>(SampleRate), 1.0e-9);

	// Switching back to FFT starts over: an empty frame, then FFT frames.
	Collector->Frames.Reset();
	Settings.AnalyzerType = EAudioToolkitSpectrumAnalyzerType::FFT;
	Provider.SetSettings(Settings);

	if (TestEqual(TEXT("Switching analyzer sends an empty frame"), Collector->Frames.Num(), 1))
	{
		TestTrue(TEXT("The frame is empty"), Collector->Frames[0].IsEmpty());
	}

	Provider.SetData(MakeView(Samples, 2));
	TestTrue(TEXT("FFT frames follow"), Collector->Frames.Num() > 1 && !Collector->Frames.Last().IsEmpty() && !Collector->Frames.Last().bLogSpacedFrequencies);

	return true;
}

// Constant-Q bands that would fall under 1 Hz are dropped.
// 256 bands at 1 per octave keep the 15 from 20 kHz down to 20 kHz / 2^14.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderConstantQBandFloorTest, "AudioWidgetToolkit.SpectrumDataProvider.ConstantQBandFloor", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderConstantQBandFloorTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	FAudioToolkitSpectrumDataProviderSettings Settings;
	Settings.AnalyzerType = EAudioToolkitSpectrumAnalyzerType::CQT;
	Settings.ConstantQNumBands = 256;
	Settings.ConstantQNumBandsPerOctave = 1.0f;

	FAudioToolkitSpectrumDataProvider Provider(Settings);
	const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
	Provider.AddReceiver(Collector);

	const TArray<float> Samples = MakeSine(8192, 1, 1000.0f, 0.5f);
	Provider.SetData(MakeView(Samples, 1));

	if (!TestEqual(TEXT("One frame"), Collector->Frames.Num(), 1))
	{
		return false;
	}

	const FAudioToolkitSpectrumFrame& Frame = Collector->Frames[0];

	TestEqual(TEXT("A value per band that fits"), Frame.PowerValues.Num(), 15);
	TestEqual(TEXT("The lowest band is 14 octaves under 20 kHz"), Frame.GetMinFrequency(), 20000.0f / 16384.0f, 1.0e-3f);
	TestEqual(TEXT("The highest band is at 20 kHz"), Frame.GetMaxFrequency(), 20000.0f, 1.0f);

	return true;
}

// A receiver that resets the provider, or sends it more samples, from inside a frame: the provider returns.
// No receiver gets a frame twice, and each gets its frames in order.
// A receiver the outer pass has not reached yet skips the frame the nested pass replaced.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderReentrantTest, "AudioWidgetToolkit.SpectrumDataProvider.Reentrant", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderReentrantTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr int32 FFTSize = 4096;

	// Runs Action when it is sent its first non-empty frame.
	class FReentrantCollector : public FFrameCollector
	{
	public:
		virtual void SetData(const FAudioToolkitSpectrumFrame& InData) override
		{
			FFrameCollector::SetData(InData);

			if (bDone || InData.IsEmpty())
			{
				return;
			}

			bDone = true;
			Action();
		}

		TFunction<void()> Action;
		bool bDone = false;
	};

	const TArray<float> Samples = MakeSine(FFTSize + 4 * HopFrames, 1, 1000.0f, 0.5f);

	{
		FAudioToolkitSpectrumDataProvider Provider;
		const TSharedRef<FReentrantCollector> Collector = MakeShared<FReentrantCollector>();
		Collector->Action = [&Provider]() { Provider.SetData(FAudioToolkitFixedSampledSequenceView()); };

		// Registered first, so the outer pass reaches it after the reentrant receiver.
		const TSharedRef<FFrameCollector> OtherCollector = MakeShared<FFrameCollector>();
		Provider.AddReceiver(OtherCollector);
		Provider.AddReceiver(Collector);

		Provider.SetData(MakeView(Samples, 1));

		if (TestEqual(TEXT("Reset: the first frame, then the empty one"), Collector->Frames.Num(), 2))
		{
			TestTrue(TEXT("Reset: the last frame is empty"), Collector->Frames[1].IsEmpty());
		}

		if (TestEqual(TEXT("Reset, other receiver: only the empty frame"), OtherCollector->Frames.Num(), 1))
		{
			TestTrue(TEXT("Reset, other receiver: the frame is empty"), OtherCollector->Frames[0].IsEmpty());
		}
	}

	{
		const TArray<float> MoreSamples = MakeSine(HopFrames, 1, 1000.0f, 0.5f);

		FAudioToolkitSpectrumDataProvider Provider;
		const TSharedRef<FReentrantCollector> Collector = MakeShared<FReentrantCollector>();
		Collector->Action = [&Provider, &MoreSamples]() { Provider.SetData(MakeView(MoreSamples, 1)); };

		const TSharedRef<FFrameCollector> OtherCollector = MakeShared<FFrameCollector>();
		Provider.AddReceiver(OtherCollector);
		Provider.AddReceiver(Collector);

		Provider.SetData(MakeView(Samples, 1));

		const int32 ExpectedNumFrames = GetExpectedNumFrames(Samples.Num() + MoreSamples.Num(), FFTSize, HopFrames);

		if (TestEqual(TEXT("More samples: a frame per period over all the samples"), Collector->Frames.Num(), ExpectedNumFrames))
		{
			for (int32 Index = 0; Index < ExpectedNumFrames; ++Index)
			{
				TestEqual(FString::Printf(TEXT("More samples: frame %d timing"), Index), Collector->Frames[Index].TimestampSeconds, static_cast<double>(Index * HopFrames) / static_cast<double>(SampleRate), 1.0e-9);
			}
		}

		// The other receiver skips the first frame, which the nested pass replaced before the outer pass reached it.
		if (TestEqual(TEXT("More samples, other receiver: every frame after the first"), OtherCollector->Frames.Num(), ExpectedNumFrames - 1))
		{
			for (int32 Index = 0; Index < ExpectedNumFrames - 1; ++Index)
			{
				TestEqual(FString::Printf(TEXT("More samples, other receiver: frame %d timing"), Index), OtherCollector->Frames[Index].TimestampSeconds, static_cast<double>((Index + 1) * HopFrames) / static_cast<double>(SampleRate), 1.0e-9);
			}
		}
	}

	return true;
}

// Frames carry the power gain that undoes their window, and 1 with no window.
// For a Blackman window it is the inverse of its mean square, 1 / (0.42^2 + 0.5^2 / 2 + 0.08^2 / 2).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderWindowPowerGainTest, "AudioWidgetToolkit.SpectrumDataProvider.WindowPowerGain", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderWindowPowerGainTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	const float BlackmanGain = 1.0f / (0.42f * 0.42f + 0.5f * 0.5f / 2.0f + 0.08f * 0.08f / 2.0f);

	// Returns the gain the first frame carries, or 0 when no frame came.
	const auto GetFirstFrameGain = [](const FAudioToolkitSpectrumDataProviderSettings& InSettings, const int32 InNumFrames)
	{
		FAudioToolkitSpectrumDataProvider Provider(InSettings);
		const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
		Provider.AddReceiver(Collector);

		const TArray<float> Samples = MakeSine(InNumFrames, 1, 1000.0f, 0.5f);
		Provider.SetData(MakeView(Samples, 1));

		return Collector->Frames.IsEmpty() ? 0.0f : Collector->Frames[0].WindowPowerGain;
	};

	FAudioToolkitSpectrumDataProviderSettings Settings;
	TestNearlyEqual(TEXT("FFT, Blackman"), GetFirstFrameGain(Settings, 4096), BlackmanGain, 0.01f);

	Settings.WindowType = EAudioToolkitSpectrumWindowType::None;
	TestNearlyEqual(TEXT("FFT, no window"), GetFirstFrameGain(Settings, 4096), 1.0f, 1.0e-5f);

	Settings = FAudioToolkitSpectrumDataProviderSettings();
	Settings.AnalyzerType = EAudioToolkitSpectrumAnalyzerType::CQT;
	TestNearlyEqual(TEXT("Constant-Q, Blackman"), GetFirstFrameGain(Settings, 8192), BlackmanGain, 0.01f);

	TestEqual(TEXT("An empty frame carries no gain"), FAudioToolkitSpectrumFrame().WindowPowerGain, 1.0f);

	return true;
}

// A cross-thread receiver reads every frame once and in order, and an empty frame where the analysis started over.
// A full inbox drops the frame being stored and starts the stream over.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumProviderCrossThreadInboxTest, "AudioWidgetToolkit.SpectrumDataProvider.CrossThreadInbox", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumProviderCrossThreadInboxTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;

	constexpr int32 FFTSize = 4096;
	constexpr int32 NumFrames = 5;
	const TArray<float> Samples = MakeSine(FFTSize + (NumFrames - 1) * HopFrames, 1, 1000.0f, 0.5f);

	{
		FAudioToolkitSpectrumDataProvider Provider;
		const TSharedRef<FCrossThreadFrameCollector> Collector = MakeShared<FCrossThreadFrameCollector>();
		Provider.AddCrossThreadReceiver(Collector);

		Provider.SetData(MakeView(Samples, 1));
		Collector->ReadAll();

		if (TestEqual(TEXT("Every frame of one read"), Collector->Frames.Num(), NumFrames))
		{
			for (int32 Index = 0; Index < NumFrames; ++Index)
			{
				TestEqual(FString::Printf(TEXT("Frame %d timing"), Index), Collector->Frames[Index].TimestampSeconds, static_cast<double>(Index * HopFrames) / static_cast<double>(SampleRate), 1.0e-9);
			}
		}

		// A reset and a new read before the reader reads again: the old frames are gone, so only the reset and the new frames come.
		Collector->Frames.Reset();
		Provider.Reset();
		Provider.SetData(MakeView(Samples, 1));
		Collector->ReadAll();

		if (TestEqual(TEXT("After a reset: the empty frame, then the new frames"), Collector->Frames.Num(), NumFrames + 1))
		{
			TestTrue(TEXT("After a reset: the first frame is empty"), Collector->Frames[0].IsEmpty());
			TestFalse(TEXT("After a reset: the next frame is not"), Collector->Frames[1].IsEmpty());
		}

		// Frames queued before a reset are read before its empty frame.
		Collector->Frames.Reset();
		Provider.SetData(MakeView(MakeSine(HopFrames, 1, 1000.0f, 0.5f), 1));
		Provider.Reset();
		Collector->ReadAll();

		if (TestEqual(TEXT("Before a reset: the queued frame, then the empty one"), Collector->Frames.Num(), 2))
		{
			TestFalse(TEXT("Before a reset: the queued frame comes first"), Collector->Frames[0].IsEmpty());
			TestTrue(TEXT("Before a reset: the empty frame comes last"), Collector->Frames[1].IsEmpty());
		}

		// A removed inbox gets its queued frames, then an empty frame; the removal applies at the next publish.
		Collector->Frames.Reset();
		Provider.SetData(MakeView(Samples, 1));
		Provider.RemoveReceiver(Collector);
		Provider.Reset();
		Collector->ReadAll();

		if (TestEqual(TEXT("Removed: the queued frames, then the empty one"), Collector->Frames.Num(), NumFrames + 1))
		{
			TestFalse(TEXT("Removed: the queued frames come first"), Collector->Frames[0].IsEmpty());
			TestTrue(TEXT("Removed: the empty frame comes last"), Collector->Frames.Last().IsEmpty());
		}
	}

	{
		using FInbox = TAudioDataChannel<FAudioToolkitSpectrumFrame>;
		constexpr int32 NumOverflowFrames = static_cast<int32>(FInbox::MaxQueuedFrames) + 3;

		FAudioToolkitSpectrumDataProvider Provider;
		const TSharedRef<FCrossThreadFrameCollector> Collector = MakeShared<FCrossThreadFrameCollector>();
		Provider.AddCrossThreadReceiver(Collector);

		Provider.SetData(MakeView(MakeSine(FFTSize + (NumOverflowFrames - 1) * HopFrames, 1, 1000.0f, 0.5f), 1));
		Collector->ReadAll();

		// Nothing reads until the end, so the queue stays full and every frame after the first MaxQueuedFrames is dropped.
		if (TestEqual(TEXT("Full inbox: the frames that fit, then an empty frame"), Collector->Frames.Num(), static_cast<int32>(FInbox::MaxQueuedFrames) + 1))
		{
			TestFalse(TEXT("Full inbox: the queued frames come first"), Collector->Frames[0].IsEmpty());
			TestTrue(TEXT("Full inbox: the empty frame comes last"), Collector->Frames.Last().IsEmpty());
		}
	}

	return true;
}

// The worker analyzes a samples provider's stream on a task pipe and sends every frame on the game thread.
// Settings changes go through the pipe and send an empty frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSpectrumAnalysisWorkerTest, "AudioWidgetToolkit.SpectrumDataProvider.AnalysisWorker", AUDIO_TOOLKIT_SPECTRUM_PROVIDER_TEST_FLAGS)
bool FAudioToolkitSpectrumAnalysisWorkerTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSpectrumDataProviderTestsPrivate;
	using namespace UE::Audio::WidgetToolkit::Tests;

	constexpr int32 FFTSize = 4096;
	constexpr int32 NumFrames = 5;

	const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(1, static_cast<int32>(SampleRate));
	const TSharedRef<FAudioToolkitSamplesDataProvider> SamplesProvider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, 50.0f);

	const TSharedRef<FAudioToolkitSpectrumAnalysisWorker> Worker = MakeShared<FAudioToolkitSpectrumAnalysisWorker>(SamplesProvider);
	const TSharedRef<FFrameCollector> Collector = MakeShared<FFrameCollector>();
	Worker->AddReceiver(Collector);

	SamplesProvider->Start();
	Worker->Start();

	// Ticks the samples provider, analyzes what it stored, then sends the frames on this thread.
	const auto PumpAndRead = [&Worker]()
	{
		PumpProviderTick();
		Worker->Update();
		Worker->WaitForQueuedTasks();
		Worker->Update();
	};

	// Read across two ticks, so the frames do not depend on one read's size.
	const TArray<float> Samples = MakeSine(FFTSize + (NumFrames - 1) * HopFrames, 1, 1000.0f, 0.5f);
	const int32 FirstChunkSamples = FFTSize + HopFrames / 2;
	Source->QueueChunk(TConstArrayView<float>(Samples).Left(FirstChunkSamples));
	PumpAndRead();
	Source->QueueChunk(TConstArrayView<float>(Samples).RightChop(FirstChunkSamples));
	PumpAndRead();

	if (TestEqual(TEXT("Every frame of the stream"), Collector->Frames.Num(), NumFrames))
	{
		for (int32 Index = 0; Index < NumFrames; ++Index)
		{
			TestEqual(FString::Printf(TEXT("Frame %d timing"), Index), Collector->Frames[Index].TimestampSeconds, static_cast<double>(Index * HopFrames) / static_cast<double>(SampleRate), 1.0e-9);
		}
	}

	TestEqual(TEXT("The latest frame is the last one sent"), Worker->GetLatestData().TimestampSeconds, static_cast<double>((NumFrames - 1) * HopFrames) / static_cast<double>(SampleRate), 1.0e-9);

	Collector->Frames.Reset();

	FAudioToolkitSpectrumDataProviderSettings Settings = Worker->GetSettings();
	Settings.WindowType = EAudioToolkitSpectrumWindowType::None;
	Worker->SetSettings(Settings);
	Worker->WaitForQueuedTasks();
	Worker->Update();

	if (TestEqual(TEXT("A settings change sends one empty frame"), Collector->Frames.Num(), 1))
	{
		TestTrue(TEXT("The frame is empty"), Collector->Frames[0].IsEmpty());
	}

	Worker->Stop();
	SamplesProvider->Stop();

	// A destroyed samples provider: the receivers get an empty frame after its last frames.
	{
		TSharedPtr<FAudioToolkitSamplesDataProvider> ShortLivedProvider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, 50.0f);
		const TSharedRef<FAudioToolkitSpectrumAnalysisWorker> OrphanedWorker = MakeShared<FAudioToolkitSpectrumAnalysisWorker>(ShortLivedProvider.ToSharedRef());
		const TSharedRef<FFrameCollector> OrphanedCollector = MakeShared<FFrameCollector>();
		OrphanedWorker->AddReceiver(OrphanedCollector);

		ShortLivedProvider->Start();
		Source->QueueChunk(Samples);
		PumpProviderTick();
		OrphanedWorker->Update();
		OrphanedWorker->WaitForQueuedTasks();
		OrphanedWorker->Update();

		TestEqual(TEXT("Orphaned: the frames before the samples provider goes"), OrphanedCollector->Frames.Num(), NumFrames);

		ShortLivedProvider.Reset();
		OrphanedWorker->Update();
		OrphanedWorker->WaitForQueuedTasks();
		OrphanedWorker->Update();

		if (TestEqual(TEXT("Orphaned: then one empty frame"), OrphanedCollector->Frames.Num(), NumFrames + 1))
		{
			TestTrue(TEXT("Orphaned: the last frame is empty"), OrphanedCollector->Frames.Last().IsEmpty());
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
