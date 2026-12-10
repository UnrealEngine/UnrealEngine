// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/MaxElement.h"
#include "AudioToolkitTestProvidersAndReceivers.h"
#include "AudioToolkitTestUtils.h"
#include "DataProviders/AudioToolkitLoudnessProvider.h"
#include "DataProviders/AudioToolkitSamplesDataProvider.h"
#include "DSP/Dsp.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace UE::Audio::WidgetToolkit::Tests
{
	namespace AudioToolkitLoudnessProviderTestsPrivate
	{
		constexpr int32 SampleRate = 48000;

		// A 997 Hz tone, the ITU-R BS.1770 reference: a full-scale sine on one channel measures -3.01 LUFS.
		constexpr float ReferenceToneHz = 997.0f;

		// One mixer buffer, the chunk size a submix delivers.
		constexpr int32 MixerBufferFrames = 480;

		// Records every delivered value, so a test can check what the provider sent and in what order.
		class FRecordingLoudnessReceiver final : public IAudioDataReceiver<FAudioToolkitLoudnessValues>
		{
		public:
			// IAudioDataReceiver interface overrides
			virtual void SetData(const FAudioToolkitLoudnessValues& InData) override
			{
				Deliveries.Add(InData);
			}

			TArray<FAudioToolkitLoudnessValues> Deliveries;
		};

		// A loudness provider with a receiver that records its deliveries.
		struct FRecordedLoudnessProvider
		{
			FRecordedLoudnessProvider()
			{
				Provider->AddReceiver(Receiver);
			}

			TSharedRef<FAudioToolkitLoudnessProvider> Provider = MakeShared<FAudioToolkitLoudnessProvider>();
			TSharedRef<FRecordingLoudnessReceiver> Receiver = MakeShared<FRecordingLoudnessReceiver>();
		};

		// InNumChannels channels of the same sine, interleaved.
		TArray<float> MakeSine(int32 InNumChannels, float InSeconds, float InFrequencyHz, float InAmplitude, float InPhaseRadians = 0.0f, int32 InSampleRate = SampleRate)
		{
			const int32 NumFrames = FMath::RoundToInt32(InSeconds * static_cast<float>(InSampleRate));

			TArray<float> Samples;
			Samples.Reserve(NumFrames * InNumChannels);

			for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
			{
				const double Phase = static_cast<double>(InPhaseRadians) + UE_DOUBLE_TWO_PI * static_cast<double>(InFrequencyHz) * static_cast<double>(FrameIndex) / static_cast<double>(InSampleRate);
				const float Sample = InAmplitude * static_cast<float>(FMath::Sin(Phase));

				for (int32 ChannelIndex = 0; ChannelIndex < InNumChannels; ++ChannelIndex)
				{
					Samples.Add(Sample);
				}
			}

			return Samples;
		}

		TArray<float> MakeSilence(int32 InNumChannels, float InSeconds)
		{
			TArray<float> Samples;
			Samples.Init(0.0f, FMath::RoundToInt32(InSeconds * static_cast<float>(SampleRate)) * InNumChannels);

			return Samples;
		}

		// Delivers InSamples to the provider directly, one view per chunk, cycling through InChunkSizesFrames.
		void FeedInChunks(FAudioToolkitLoudnessProvider& InProvider, TConstArrayView<float> InSamples, int32 InNumChannels, TConstArrayView<int32> InChunkSizesFrames = MakeArrayView(&MixerBufferFrames, 1))
		{
			int32 Offset = 0;
			int32 SizeIndex = 0;

			while (Offset < InSamples.Num())
			{
				const int32 NumChunkSamples = FMath::Min(InChunkSizesFrames[SizeIndex % InChunkSizesFrames.Num()] * InNumChannels, InSamples.Num() - Offset);

				InProvider.SetData(MakeView(InSamples.Slice(Offset, NumChunkSamples), static_cast<uint32>(InNumChannels), static_cast<uint32>(SampleRate)));

				Offset += NumChunkSamples;
				++SizeIndex;
			}
		}

		// Queues InSamples on the source in mixer buffers and ticks the samples provider until all of them are read. Returns
		// false when a tick reads nothing, so a provider that stops reading fails the test instead of hanging it.
		bool FeedThroughSamplesProvider(FTestSampleSource& InSource, TConstArrayView<float> InSamples)
		{
			const int32 ChunkSizesFrames[] = { MixerBufferFrames };
			InSource.QueueInChunks(InSamples, ChunkSizesFrames);

			while (InSource.GetNumQueuedChunks() > 0)
			{
				const int32 NumQueuedChunks = InSource.GetNumQueuedChunks();
				PumpProviderTick();

				if (InSource.GetNumQueuedChunks() == NumQueuedChunks)
				{
					return false;
				}
			}

			return true;
		}

		bool IsEmptyResult(const FAudioToolkitLoudnessValues& InValues)
		{
			return InValues.AnalysisTimeSeconds == 0.0f
				&& !InValues.MomentaryLoudness.IsSet()
				&& !InValues.ShortTermLoudness.IsSet()
				&& !InValues.IntegratedLoudness.IsSet()
				&& !InValues.LoudnessRange.IsSet()
				&& !InValues.TruePeakDb.IsSet();
		}

		// The highest true peak over every delivery, the value a meter holding its max would show; unset when none measured one.
		TOptional<float> FindMaxTruePeakDb(TConstArrayView<FAudioToolkitLoudnessValues> InDeliveries)
		{
			TOptional<float> MaxTruePeakDb;

			for (const FAudioToolkitLoudnessValues& Values : InDeliveries)
			{
				if (Values.TruePeakDb.IsSet())
				{
					MaxTruePeakDb = FMath::Max(MaxTruePeakDb.Get(Values.TruePeakDb.GetValue()), Values.TruePeakDb.GetValue());
				}
			}

			return MaxTruePeakDb;
		}
	}

	// A full-scale reference tone on one channel measures -3.01 LUFS momentary, short term and integrated.
	// The tolerance allows for the analyzer's FFT-based K-weighting.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderSineLevelTest, "AudioWidgetToolkit.LoudnessProvider.SineLevel", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderSineLevelTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr float ExpectedLoudness = -3.01f;
		constexpr float LoudnessTolerance = 0.5f;
		constexpr float ToneSeconds = 5.0f;

		const FRecordedLoudnessProvider Loudness;
		FeedInChunks(*Loudness.Provider, MakeSine(1, ToneSeconds, ReferenceToneHz, 1.0f), 1);

		UTEST_FALSE("Values were delivered", Loudness.Receiver->Deliveries.IsEmpty());

		const FAudioToolkitLoudnessValues& Values = Loudness.Receiver->Deliveries.Last();

		UTEST_EQUAL_TOLERANCE("The analysis time is the length of the tone", Values.AnalysisTimeSeconds, ToneSeconds, UE_KINDA_SMALL_NUMBER);
		UTEST_TRUE("The momentary loudness is measured", Values.MomentaryLoudness.IsSet());
		UTEST_TRUE("The short term loudness is measured", Values.ShortTermLoudness.IsSet());
		UTEST_TRUE("The integrated loudness is measured", Values.IntegratedLoudness.IsSet());
		UTEST_EQUAL_TOLERANCE("The momentary loudness is the reference level", Values.MomentaryLoudness.GetValue(), ExpectedLoudness, LoudnessTolerance);
		UTEST_EQUAL_TOLERANCE("The short term loudness is the reference level", Values.ShortTermLoudness.GetValue(), ExpectedLoudness, LoudnessTolerance);
		UTEST_EQUAL_TOLERANCE("The integrated loudness is the reference level", Values.IntegratedLoudness.GetValue(), ExpectedLoudness, LoudnessTolerance);

		return true;
	}

	// The same audio in different chunk sizes ends with the same values: the analysis depends on the samples, not on how they arrive.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderChunkSizesTest, "AudioWidgetToolkit.LoudnessProvider.ChunkSizes", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderChunkSizesTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr int32 NumChannels = 2;

		// A loud and a quiet section, so the short term loudness moves and the loudness range has something to measure.
		TArray<float> Samples = MakeSine(NumChannels, 4.0f, ReferenceToneHz, 0.5f);
		Samples.Append(MakeSine(NumChannels, 4.0f, 220.0f, 0.05f));

		const FRecordedLoudnessProvider EvenLoudness;
		const FRecordedLoudnessProvider UnevenLoudness;

		const int32 UnevenChunkSizesFrames[] = { 37, 1024, 511, 4096, 1 };
		FeedInChunks(*EvenLoudness.Provider, Samples, NumChannels);
		FeedInChunks(*UnevenLoudness.Provider, Samples, NumChannels, UnevenChunkSizesFrames);

		UTEST_FALSE("The even feed delivered values", EvenLoudness.Receiver->Deliveries.IsEmpty());
		UTEST_FALSE("The uneven feed delivered values", UnevenLoudness.Receiver->Deliveries.IsEmpty());

		const FAudioToolkitLoudnessValues& Even = EvenLoudness.Receiver->Deliveries.Last();
		const FAudioToolkitLoudnessValues& Uneven = UnevenLoudness.Receiver->Deliveries.Last();

		UTEST_EQUAL_TOLERANCE("Same analysis time", Uneven.AnalysisTimeSeconds, Even.AnalysisTimeSeconds, UE_KINDA_SMALL_NUMBER);
		UTEST_TRUE("Both measured the momentary loudness", Even.MomentaryLoudness.IsSet() && Uneven.MomentaryLoudness.IsSet());
		UTEST_TRUE("Both measured the short term loudness", Even.ShortTermLoudness.IsSet() && Uneven.ShortTermLoudness.IsSet());
		UTEST_TRUE("Both measured the integrated loudness", Even.IntegratedLoudness.IsSet() && Uneven.IntegratedLoudness.IsSet());
		UTEST_EQUAL_TOLERANCE("Same momentary loudness", Uneven.MomentaryLoudness.GetValue(), Even.MomentaryLoudness.GetValue(), UE_KINDA_SMALL_NUMBER);
		UTEST_EQUAL_TOLERANCE("Same short term loudness", Uneven.ShortTermLoudness.GetValue(), Even.ShortTermLoudness.GetValue(), UE_KINDA_SMALL_NUMBER);
		UTEST_EQUAL_TOLERANCE("Same integrated loudness", Uneven.IntegratedLoudness.GetValue(), Even.IntegratedLoudness.GetValue(), UE_KINDA_SMALL_NUMBER);
		UTEST_TRUE("Both measured the loudness range", Even.LoudnessRange.IsSet() && Uneven.LoudnessRange.IsSet());
		UTEST_EQUAL_TOLERANCE("Same loudness range lower bound", Uneven.LoudnessRange->Min, Even.LoudnessRange->Min, UE_KINDA_SMALL_NUMBER);
		UTEST_EQUAL_TOLERANCE("Same loudness range upper bound", Uneven.LoudnessRange->Max, Even.LoudnessRange->Max, UE_KINDA_SMALL_NUMBER);

		const TOptional<float> EvenMaxTruePeakDb = FindMaxTruePeakDb(EvenLoudness.Receiver->Deliveries);
		const TOptional<float> UnevenMaxTruePeakDb = FindMaxTruePeakDb(UnevenLoudness.Receiver->Deliveries);

		UTEST_TRUE("Both measured a true peak", EvenMaxTruePeakDb.IsSet() && UnevenMaxTruePeakDb.IsSet());
		UTEST_EQUAL_TOLERANCE("Same highest true peak", UnevenMaxTruePeakDb.GetValue(), EvenMaxTruePeakDb.GetValue(), UE_KINDA_SMALL_NUMBER);

		return true;
	}

	// Silence after a tone, then between two tones, does not lower the integrated loudness: the gate leaves the silent blocks
	// out. Without the gate, the silence would lower it by 3.01 LU after the first tone and 1.76 LU after the second.
	// Checked at the end of the silence too, where the momentary and short term loudness have gone silent.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderGatingTest, "AudioWidgetToolkit.LoudnessProvider.Gating", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderGatingTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr float SectionSeconds = 10.0f;

		// Only the blocks that straddle a tone edge differ from the tone alone.
		constexpr float GatingTolerance = 0.5f;

		const TArray<float> Tone = MakeSine(1, SectionSeconds, ReferenceToneHz, 0.5f);

		TArray<float> ToneSilence = Tone;
		ToneSilence.Append(MakeSilence(1, SectionSeconds));

		const FRecordedLoudnessProvider ToneLoudness;
		const FRecordedLoudnessProvider GappedLoudness;

		FeedInChunks(*ToneLoudness.Provider, Tone, 1);
		FeedInChunks(*GappedLoudness.Provider, ToneSilence, 1);

		UTEST_FALSE("The tone delivered values", ToneLoudness.Receiver->Deliveries.IsEmpty());
		UTEST_FALSE("The tone and silence delivered values", GappedLoudness.Receiver->Deliveries.IsEmpty());

		const TOptional<float>& ToneIntegrated = ToneLoudness.Receiver->Deliveries.Last().IntegratedLoudness;
		const TOptional<float> SilenceIntegrated = GappedLoudness.Receiver->Deliveries.Last().IntegratedLoudness;

		UTEST_TRUE("Both measured the integrated loudness", ToneIntegrated.IsSet() && SilenceIntegrated.IsSet());
		UTEST_EQUAL_TOLERANCE("The silence after the tone does not lower the integrated loudness", SilenceIntegrated.GetValue(), ToneIntegrated.GetValue(), GatingTolerance);

		const FAudioToolkitLoudnessValues& SilenceValues = GappedLoudness.Receiver->Deliveries.Last();

		UTEST_FALSE("The silence leaves the momentary loudness unset", SilenceValues.MomentaryLoudness.IsSet());
		UTEST_FALSE("The silence leaves the short term loudness unset", SilenceValues.ShortTermLoudness.IsSet());
		UTEST_FALSE("The silence leaves the true peak unset", SilenceValues.TruePeakDb.IsSet());

		FeedInChunks(*GappedLoudness.Provider, Tone, 1);

		const TOptional<float>& GappedIntegrated = GappedLoudness.Receiver->Deliveries.Last().IntegratedLoudness;

		UTEST_TRUE("The gapped tone measured the integrated loudness", GappedIntegrated.IsSet());
		UTEST_EQUAL_TOLERANCE("The silence between the tones does not lower the integrated loudness", GappedIntegrated.GetValue(), ToneIntegrated.GetValue(), GatingTolerance);

		return true;
	}

	// A sine at a quarter of the sample rate, 45 degrees out of phase, has every sample at 0.707 (-3 dBFS) while the wave
	// between them reaches 1.0 (0 dBTP), so the true peak reads above the highest sample.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderTruePeakTest, "AudioWidgetToolkit.LoudnessProvider.TruePeak", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderTruePeakTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr float QuarterSampleRateHz = static_cast<float>(SampleRate) / 4.0f;
		constexpr float PhaseRadians = UE_PI / 4.0f;

		const TArray<float> Samples = MakeSine(1, 1.0f, QuarterSampleRateHz, 1.0f, PhaseRadians);

		const FRecordedLoudnessProvider Loudness;
		FeedInChunks(*Loudness.Provider, Samples, 1);

		UTEST_FALSE("Values were delivered", Loudness.Receiver->Deliveries.IsEmpty());

		const float* const MaxSample = Algo::MaxElement(Samples);
		UTEST_NOT_NULL("The signal has samples", MaxSample);

		const float MaxSampleDb = ::Audio::ConvertToDecibels(*MaxSample);

		const TOptional<float> MaxTruePeakDb = FindMaxTruePeakDb(Loudness.Receiver->Deliveries);
		UTEST_TRUE("A true peak was measured", MaxTruePeakDb.IsSet());

		// The wave peaks 3 dB above its samples; 2 and 4 dB leave room for the oversampling filter.
		UTEST_TRUE("The true peak reads above the highest sample", MaxTruePeakDb.GetValue() > MaxSampleDb + 2.0f);
		UTEST_TRUE("The true peak reads no higher than the wave", MaxTruePeakDb.GetValue() < MaxSampleDb + 4.0f);

		return true;
	}

	// A level that starts abruptly reads to the true peak filter as a step from its zeroed history, which it overshoots by
	// 0.95 dB. The first frames of an analysis, and of one Reset starts over, count with their sample peak instead.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderTruePeakWarmupTest, "AudioWidgetToolkit.LoudnessProvider.TruePeakWarmup", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderTruePeakWarmupTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr float Level = 0.5f;

		// Settled on a constant level, the filter reads at most 0.02 dB above it.
		constexpr float TruePeakToleranceDb = 0.1f;

		TArray<float> Samples;
		Samples.Init(Level, SampleRate / 10);

		const float LevelDb = ::Audio::ConvertToDecibels(Level);
		const FRecordedLoudnessProvider Loudness;

		FeedInChunks(*Loudness.Provider, Samples, 1);

		const TOptional<float> FirstMaxTruePeakDb = FindMaxTruePeakDb(Loudness.Receiver->Deliveries);

		UTEST_TRUE("The first analysis measured a true peak", FirstMaxTruePeakDb.IsSet());
		UTEST_EQUAL_TOLERANCE("The first analysis reads the level", FirstMaxTruePeakDb.GetValue(), LevelDb, TruePeakToleranceDb);

		Loudness.Provider->Reset();
		Loudness.Receiver->Deliveries.Reset();
		FeedInChunks(*Loudness.Provider, Samples, 1);

		const TOptional<float> ResetMaxTruePeakDb = FindMaxTruePeakDb(Loudness.Receiver->Deliveries);

		UTEST_TRUE("The analysis after Reset measured a true peak", ResetMaxTruePeakDb.IsSet());
		UTEST_EQUAL_TOLERANCE("The analysis after Reset reads the level", ResetMaxTruePeakDb.GetValue(), LevelDb, TruePeakToleranceDb);

		return true;
	}

	// Through a samples provider: a change of channel count, then of sample rate, each reach the loudness provider as an
	// empty result before the values at the new format, whose analysis time starts over.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderFormatChangeTest, "AudioWidgetToolkit.LoudnessProvider.FormatChange", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderFormatChangeTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr float WindowMs = 100.0f;
		constexpr float SectionSeconds = 1.0f;
		constexpr int32 OtherSampleRate = 44100;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(2, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> SamplesProvider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, WindowMs);

		const TSharedRef<FAudioToolkitLoudnessProvider> Provider = MakeShared<FAudioToolkitLoudnessProvider>();
		const TSharedRef<FRecordingLoudnessReceiver> Receiver = MakeShared<FRecordingLoudnessReceiver>();
		Provider->AddReceiver(Receiver);

		SamplesProvider->AddStreamReceiver(Provider);
		SamplesProvider->Start();

		UTEST_TRUE("The stereo tone was read", FeedThroughSamplesProvider(*Source, MakeSine(2, SectionSeconds, ReferenceToneHz, 0.5f)));

		UTEST_FALSE("The stereo tone delivered values", Receiver->Deliveries.IsEmpty());
		UTEST_TRUE("The stereo tone is measured", Receiver->Deliveries.Last().MomentaryLoudness.IsSet());

		// A change of channel count.
		Receiver->Deliveries.Reset();
		Source->SetFormat(1, SampleRate);
		UTEST_TRUE("The mono tone was read", FeedThroughSamplesProvider(*Source, MakeSine(1, SectionSeconds, ReferenceToneHz, 0.5f)));

		UTEST_TRUE("The mono tone delivered an empty result and values", Receiver->Deliveries.Num() > 1);
		UTEST_TRUE("The channel count change delivered the empty result first", IsEmptyResult(Receiver->Deliveries[0]));
		UTEST_TRUE("The mono tone is measured", Receiver->Deliveries.Last().MomentaryLoudness.IsSet());
		UTEST_EQUAL_TOLERANCE("The analysis time starts over at the channel count change", Receiver->Deliveries.Last().AnalysisTimeSeconds, SectionSeconds, UE_KINDA_SMALL_NUMBER);

		// A change of sample rate.
		Receiver->Deliveries.Reset();
		Source->SetFormat(1, OtherSampleRate);
		UTEST_TRUE("The 44.1 kHz tone was read", FeedThroughSamplesProvider(*Source, MakeSine(1, SectionSeconds, ReferenceToneHz, 0.5f, 0.0f, OtherSampleRate)));

		UTEST_TRUE("The 44.1 kHz tone delivered an empty result and values", Receiver->Deliveries.Num() > 1);
		UTEST_TRUE("The sample rate change delivered the empty result first", IsEmptyResult(Receiver->Deliveries[0]));
		UTEST_TRUE("The 44.1 kHz tone is measured", Receiver->Deliveries.Last().MomentaryLoudness.IsSet());
		UTEST_EQUAL_TOLERANCE("The analysis time starts over at the sample rate change", Receiver->Deliveries.Last().AnalysisTimeSeconds, SectionSeconds, UE_KINDA_SMALL_NUMBER);

		SamplesProvider->Stop();

		return true;
	}

	// Through a samples provider: a tick with no new samples delivers nothing, and Reset delivers the empty result.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderNoNewAudioTest, "AudioWidgetToolkit.LoudnessProvider.NoNewAudio", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderNoNewAudioTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr float WindowMs = 100.0f;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(1, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> SamplesProvider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, WindowMs);

		const TSharedRef<FAudioToolkitLoudnessProvider> Provider = MakeShared<FAudioToolkitLoudnessProvider>();
		const TSharedRef<FRecordingLoudnessReceiver> Receiver = MakeShared<FRecordingLoudnessReceiver>();
		Provider->AddReceiver(Receiver);

		SamplesProvider->AddStreamReceiver(Provider);
		SamplesProvider->Start();

		UTEST_TRUE("The tone was read", FeedThroughSamplesProvider(*Source, MakeSine(1, 1.0f, ReferenceToneHz, 0.5f)));

		const int32 NumDeliveriesWithAudio = Receiver->Deliveries.Num();
		UTEST_TRUE("The tone delivered values", NumDeliveriesWithAudio > 0);

		for (int32 TickIndex = 0; TickIndex < 10; ++TickIndex)
		{
			PumpProviderTick();
		}

		UTEST_EQUAL("Ticks with no new samples delivered nothing", Receiver->Deliveries.Num(), NumDeliveriesWithAudio);

		Provider->Reset();

		UTEST_EQUAL("Reset delivered once", Receiver->Deliveries.Num(), NumDeliveriesWithAudio + 1);
		UTEST_TRUE("Reset delivered the empty result", IsEmptyResult(Receiver->Deliveries.Last()));
		UTEST_TRUE("The latest data is the empty result", IsEmptyResult(Provider->GetLatestData()));

		SamplesProvider->Stop();

		return true;
	}

	// Through a samples provider: Reset, then a capture restart, each start the analysis over in the same format. A quiet tone
	// after a loud one then measures as if analyzed alone: the loud tone is gone from the integrated loudness.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessProviderRestartTest, "AudioWidgetToolkit.LoudnessProvider.Restart", AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS)
	bool FAudioToolkitLoudnessProviderRestartTest::RunTest(const FString&)
	{
		using namespace AudioToolkitLoudnessProviderTestsPrivate;

		constexpr float WindowMs = 100.0f;
		constexpr float SectionSeconds = 3.0f;

		const TArray<float> LoudTone = MakeSine(1, SectionSeconds, ReferenceToneHz, 0.5f);
		const TArray<float> QuietTone = MakeSine(1, SectionSeconds, ReferenceToneHz, 0.05f);

		const FRecordedLoudnessProvider QuietAlone;

		FeedInChunks(*QuietAlone.Provider, QuietTone, 1);

		UTEST_FALSE("The quiet tone alone delivered values", QuietAlone.Receiver->Deliveries.IsEmpty());

		const TOptional<float> QuietAloneIntegrated = QuietAlone.Receiver->Deliveries.Last().IntegratedLoudness;

		UTEST_TRUE("The quiet tone alone measured the integrated loudness", QuietAloneIntegrated.IsSet());

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(1, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> SamplesProvider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, WindowMs);
		const FRecordedLoudnessProvider Loudness;

		SamplesProvider->AddStreamReceiver(Loudness.Provider);
		SamplesProvider->Start();

		// Reset.
		UTEST_TRUE("The loud tone before Reset was read", FeedThroughSamplesProvider(*Source, LoudTone));
		Loudness.Provider->Reset();
		Loudness.Receiver->Deliveries.Reset();
		UTEST_TRUE("The quiet tone after Reset was read", FeedThroughSamplesProvider(*Source, QuietTone));

		UTEST_FALSE("The quiet tone after Reset delivered values", Loudness.Receiver->Deliveries.IsEmpty());

		const FAudioToolkitLoudnessValues& AfterReset = Loudness.Receiver->Deliveries.Last();

		UTEST_EQUAL_TOLERANCE("The analysis time starts over at Reset", AfterReset.AnalysisTimeSeconds, SectionSeconds, UE_KINDA_SMALL_NUMBER);
		UTEST_TRUE("The quiet tone after Reset measured the integrated loudness", AfterReset.IntegratedLoudness.IsSet());
		UTEST_EQUAL_TOLERANCE("The loud tone is gone from the integrated loudness after Reset", AfterReset.IntegratedLoudness.GetValue(), QuietAloneIntegrated.GetValue(), UE_KINDA_SMALL_NUMBER);

		// A capture restart.
		UTEST_TRUE("The loud tone before the capture restart was read", FeedThroughSamplesProvider(*Source, LoudTone));
		Loudness.Receiver->Deliveries.Reset();
		Source->RestartCapture();
		UTEST_TRUE("The quiet tone after the capture restart was read", FeedThroughSamplesProvider(*Source, QuietTone));

		UTEST_TRUE("The capture restart delivered an empty result and values", Loudness.Receiver->Deliveries.Num() > 1);
		UTEST_TRUE("The capture restart delivered the empty result first", IsEmptyResult(Loudness.Receiver->Deliveries[0]));

		const FAudioToolkitLoudnessValues& AfterRestart = Loudness.Receiver->Deliveries.Last();

		UTEST_EQUAL_TOLERANCE("The analysis time starts over at the capture restart", AfterRestart.AnalysisTimeSeconds, SectionSeconds, UE_KINDA_SMALL_NUMBER);
		UTEST_TRUE("The quiet tone after the capture restart measured the integrated loudness", AfterRestart.IntegratedLoudness.IsSet());
		UTEST_EQUAL_TOLERANCE("The loud tone is gone from the integrated loudness after the capture restart", AfterRestart.IntegratedLoudness.GetValue(), QuietAloneIntegrated.GetValue(), UE_KINDA_SMALL_NUMBER);

		SamplesProvider->Stop();

		return true;
	}
}

#undef AUDIO_TOOLKIT_LOUDNESS_PROVIDER_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
