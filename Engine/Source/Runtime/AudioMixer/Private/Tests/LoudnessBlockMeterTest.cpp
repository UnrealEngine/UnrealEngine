// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoudnessAccumulator.h"
#include "LoudnessBlockMeter.h"
#include "DSP/Dsp.h"
#include "DSP/DynamicsProcessor.h"
#include "DSP/EnvelopeFollower.h"
#include "DSP/FloatArrayMath.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// Named so the helpers stay unique when unity builds combine the test files.
namespace LoudnessBlockMeterTestPrivate
{
	constexpr float TestSampleRate = 48000.f;
	constexpr int32 TestCallbackFrames = 480;
	constexpr float TestSampleRates[] = { 22050.f, 32000.f, 44100.f, 48000.f, 96000.f };

	struct FStereoSineMeasurement
	{
		const float SampleRate;
		Audio::FLoudnessBlockMeter Meter;
		Audio::FLoudnessSlidingWindow Sliding;
		Audio::FGatedLoudnessHistogram MomentaryHistogram;
		Audio::FLoudnessHistogram ShortTermHistogram;
		float LastMomentaryLufs = Audio::BS1770::MinLufs;
		float LastShortTermLufs = Audio::BS1770::MinLufs;
		float MaxTruePeak = 0.f;
		bool bAllBlocksTruePeak = true;
		int32 NumTruePeakBlocks = 0;
		int32 NumClippedSamples = 0;
		double Phase = 0.0;

		explicit FStereoSineMeasurement(float InSampleRate = TestSampleRate)
			: SampleRate(InSampleRate)
			, Meter(MakeArrayView({ EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight }), InSampleRate)
		{
		}

		// Amplitude is in dBFS relative to a full-scale sine, matching the EBU Tech 3341/3342 test signals.
		void AddSine(float InFrequency, float InAmplitudeDbfs, float InSeconds)
		{
			const float Amplitude = FMath::Pow(10.f, InAmplitudeDbfs / 20.f);
			const double PhaseIncrement = UE_DOUBLE_TWO_PI * InFrequency / SampleRate;

			TArray<float> Buffer;
			Buffer.SetNumUninitialized(TestCallbackFrames * 2);

			int32 NumFramesRemaining = FMath::RoundToInt32(InSeconds * SampleRate);
			while (NumFramesRemaining > 0)
			{
				const int32 NumFrames = FMath::Min(NumFramesRemaining, TestCallbackFrames);
				for (int32 Frame = 0; Frame < NumFrames; ++Frame)
				{
					const float Sample = Amplitude * static_cast<float>(FMath::Sin(Phase));
					Buffer[Frame * 2] = Sample;
					Buffer[Frame * 2 + 1] = Sample;
					Phase = FMath::Fmod(Phase + PhaseIncrement, UE_DOUBLE_TWO_PI);
				}

				Meter.ProcessAudio(MakeArrayView(Buffer.GetData(), NumFrames * 2), [this](const Audio::FLoudnessBlock& InBlock)
				{
					Sliding.AddBlock(InBlock.WeightedMeanSquare);
					MaxTruePeak = FMath::Max(MaxTruePeak, InBlock.Peak);
					bAllBlocksTruePeak &= InBlock.bIsTruePeak;
					NumTruePeakBlocks += InBlock.bIsTruePeak ? 1 : 0;
					NumClippedSamples += InBlock.NumClippedSamples;
					if (Sliding.IsMomentaryValid())
					{
						LastMomentaryLufs = Audio::BS1770::MeanSquareToLufs(Sliding.GetMomentaryMeanSquare());
						MomentaryHistogram.Add(Sliding.GetMomentaryMeanSquare());
					}
					if (Sliding.IsShortTermValid())
					{
						LastShortTermLufs = Audio::BS1770::MeanSquareToLufs(Sliding.GetShortTermMeanSquare());
						ShortTermHistogram.Add(Sliding.GetShortTermMeanSquare());
					}
				});

				NumFramesRemaining -= NumFrames;
			}
		}

		float GetGatedLoudness() const
		{
			return MomentaryHistogram.ComputeGatedLoudness().Get(Audio::BS1770::MinLufs);
		}

		float GetLoudnessRange() const
		{
			return ShortTermHistogram.ComputeLoudnessRange().Get(-1.f);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterReferenceLevelTest,
	"Audio.LoudnessMonitor.BlockMeter.ReferenceLevel",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterReferenceLevelTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	// EBU Tech 3341 case 1/2: a 1kHz stereo sine at -23 dBFS reads -23 LUFS momentary, short-term and integrated.
	FStereoSineMeasurement Measurement;
	Measurement.AddSine(1000.f, -23.f, 20.f);

	TestNearlyEqual(TEXT("Momentary"), Measurement.LastMomentaryLufs, -23.f, 0.1f);
	TestNearlyEqual(TEXT("Short-term"), Measurement.LastShortTermLufs, -23.f, 0.1f);
	TestNearlyEqual(TEXT("Integrated"), Measurement.GetGatedLoudness(), -23.f, 0.1f);
	TestEqual(TEXT("No clipped samples"), Measurement.NumClippedSamples, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterGatingTest,
	"Audio.LoudnessMonitor.BlockMeter.Gating",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterGatingTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	{
		// EBU Tech 3341 case 3: the -36 dBFS sections fall below the relative gate.
		FStereoSineMeasurement Measurement;
		Measurement.AddSine(1000.f, -36.f, 10.f);
		Measurement.AddSine(1000.f, -23.f, 60.f);
		Measurement.AddSine(1000.f, -36.f, 10.f);
		TestNearlyEqual(TEXT("Relative gate"), Measurement.GetGatedLoudness(), -23.f, 0.1f);
	}

	{
		// EBU Tech 3341 case 4: adds -72 dBFS sections that fall below the absolute gate.
		FStereoSineMeasurement Measurement;
		Measurement.AddSine(1000.f, -72.f, 10.f);
		Measurement.AddSine(1000.f, -36.f, 10.f);
		Measurement.AddSine(1000.f, -23.f, 60.f);
		Measurement.AddSine(1000.f, -36.f, 10.f);
		Measurement.AddSine(1000.f, -72.f, 10.f);
		TestNearlyEqual(TEXT("Absolute and relative gate"), Measurement.GetGatedLoudness(), -23.f, 0.1f);
	}

	{
		FStereoSineMeasurement Measurement;
		Measurement.AddSine(1000.f, -90.f, 5.f);
		TestFalse(TEXT("Silence has no gated loudness"), Measurement.MomentaryHistogram.ComputeGatedLoudness().IsSet());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterSampleRatesTest,
	"Audio.LoudnessMonitor.BlockMeter.SampleRates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterSampleRatesTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	for (const float SampleRate : TestSampleRates)
	{
		{
			// EBU Tech 3341 case 1/2.
			FStereoSineMeasurement Measurement(SampleRate);
			Measurement.AddSine(1000.f, -23.f, 20.f);
			TestNearlyEqual(*FString::Printf(TEXT("Momentary at %.0f Hz"), SampleRate), Measurement.LastMomentaryLufs, -23.f, 0.1f);
			TestNearlyEqual(*FString::Printf(TEXT("Short-term at %.0f Hz"), SampleRate), Measurement.LastShortTermLufs, -23.f, 0.1f);
			TestNearlyEqual(*FString::Printf(TEXT("Integrated at %.0f Hz"), SampleRate), Measurement.GetGatedLoudness(), -23.f, 0.1f);
			TestNearlyEqual(*FString::Printf(TEXT("True peak at %.0f Hz"), SampleRate), Audio::ConvertToDecibels(Measurement.MaxTruePeak), -23.f, 0.5f);
		}
		{
			// EBU Tech 3341 case 4.
			FStereoSineMeasurement Measurement(SampleRate);
			Measurement.AddSine(1000.f, -72.f, 10.f);
			Measurement.AddSine(1000.f, -36.f, 10.f);
			Measurement.AddSine(1000.f, -23.f, 60.f);
			Measurement.AddSine(1000.f, -36.f, 10.f);
			Measurement.AddSine(1000.f, -72.f, 10.f);
			TestNearlyEqual(*FString::Printf(TEXT("Absolute and relative gate at %.0f Hz"), SampleRate), Measurement.GetGatedLoudness(), -23.f, 0.1f);
		}
		{
			// EBU Tech 3342 case 1.
			FStereoSineMeasurement Measurement(SampleRate);
			Measurement.AddSine(1000.f, -20.f, 20.f);
			Measurement.AddSine(1000.f, -30.f, 20.f);
			TestNearlyEqual(*FString::Printf(TEXT("LRA at %.0f Hz"), SampleRate), Measurement.GetLoudnessRange(), 10.f, 1.f);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterLoudnessRangeTest,
	"Audio.LoudnessMonitor.BlockMeter.LoudnessRange",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterLoudnessRangeTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	{
		// EBU Tech 3342 case 1.
		FStereoSineMeasurement Measurement;
		Measurement.AddSine(1000.f, -20.f, 20.f);
		Measurement.AddSine(1000.f, -30.f, 20.f);
		TestNearlyEqual(TEXT("LRA 10 LU"), Measurement.GetLoudnessRange(), 10.f, 1.f);
	}

	{
		// EBU Tech 3342 case 2.
		FStereoSineMeasurement Measurement;
		Measurement.AddSine(1000.f, -20.f, 20.f);
		Measurement.AddSine(1000.f, -15.f, 20.f);
		TestNearlyEqual(TEXT("LRA 5 LU"), Measurement.GetLoudnessRange(), 5.f, 1.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterPeakTest,
	"Audio.LoudnessMonitor.BlockMeter.Peak",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterPeakTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	{
		FStereoSineMeasurement Measurement;
		Measurement.AddSine(1000.f, -6.f, 2.f);
		TestNearlyEqual(TEXT("True peak of a -6 dBFS sine"), Audio::ConvertToDecibels(Measurement.MaxTruePeak), -6.f, 0.2f);
		TestEqual(TEXT("No clipped samples below full scale"), Measurement.NumClippedSamples, 0);
	}

	{
		// A quarter-sample-rate tone 45 degrees off its peak: every sample sits 3 dB below the peak between them.
		FStereoSineMeasurement TruePeakMeasurement;
		TruePeakMeasurement.Phase = UE_DOUBLE_PI / 4.0;
		TruePeakMeasurement.AddSine(TestSampleRate / 4.f, -6.f, 1.f);
		TestNearlyEqual(TEXT("True peak finds the peak between samples"), Audio::ConvertToDecibels(TruePeakMeasurement.MaxTruePeak), -6.f, 0.5f);
		TestTrue(TEXT("Settled blocks are marked as true peak"), TruePeakMeasurement.NumTruePeakBlocks > 0);

		FStereoSineMeasurement SamplePeakMeasurement;
		SamplePeakMeasurement.Meter.SetTruePeakEnabled(false);
		SamplePeakMeasurement.Phase = UE_DOUBLE_PI / 4.0;
		SamplePeakMeasurement.AddSine(TestSampleRate / 4.f, -6.f, 1.f);
		TestNearlyEqual(TEXT("Sample peak misses it"), Audio::ConvertToDecibels(SamplePeakMeasurement.MaxTruePeak), -9.01f, 0.2f);
	}

	{
		FStereoSineMeasurement Measurement;
		Measurement.AddSine(1000.f, 3.f, 1.f);
		TestTrue(TEXT("Samples above full scale are counted as clipped"), Measurement.NumClippedSamples > 0);
		TestTrue(TEXT("True peak above full scale"), Measurement.MaxTruePeak > 1.f);
	}

	{
		FStereoSineMeasurement Measurement;
		Measurement.Meter.SetTruePeakEnabled(false);
		Measurement.AddSine(1000.f, -6.f, 2.f);
		TestEqual(TEXT("Every block is marked as sample peak when true peak is disabled"), Measurement.NumTruePeakBlocks, 0);
		TestTrue(TEXT("Sample peak does not exceed true peak"), Audio::ConvertToDecibels(Measurement.MaxTruePeak) <= -6.f + 0.01f);
		TestNearlyEqual(TEXT("Sample peak of a -6 dBFS sine"), Audio::ConvertToDecibels(Measurement.MaxTruePeak), -6.f, 0.5f);
		TestNearlyEqual(TEXT("Loudness is unaffected by the peak mode"), Measurement.LastMomentaryLufs, -6.f, 0.1f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterChannelLayoutTest,
	"Audio.LoudnessMonitor.BlockMeter.ChannelLayout",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterChannelLayoutTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	// A quad device in its own order, whose last channel is a surround rather than the LFE of the mixer's default order.
	const EAudioMixerChannel::Type QuadTypes[] = { EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight, EAudioMixerChannel::BackLeft, EAudioMixerChannel::BackRight };
	constexpr int32 NumChannels = UE_ARRAY_COUNT(QuadTypes);
	Audio::FLoudnessBlockMeter Meter(QuadTypes, TestSampleRate);
	Audio::FLoudnessSlidingWindow Sliding;

	// A -23 dBFS 1 kHz tone on the back-right channel alone reads 1.5 dB louder than on a front channel (BS.1770 surround weight).
	TArray<float> Buffer;
	Buffer.SetNumZeroed(TestCallbackFrames * NumChannels);
	const float Amplitude = FMath::Pow(10.f, -23.f / 20.f);
	double Phase = 0.0;
	for (int32 Callback = 0; Callback < 100; ++Callback)
	{
		for (int32 Frame = 0; Frame < TestCallbackFrames; ++Frame)
		{
			Buffer[Frame * NumChannels + 3] = Amplitude * static_cast<float>(FMath::Sin(Phase));
			Phase = FMath::Fmod(Phase + UE_DOUBLE_TWO_PI * 1000.0 / TestSampleRate, UE_DOUBLE_TWO_PI);
		}
		Meter.ProcessAudio(Buffer, [&Sliding](const Audio::FLoudnessBlock& InBlock) { Sliding.AddBlock(InBlock.WeightedMeanSquare); });
	}
	TestNearlyEqual(TEXT("Back-right is weighted as a surround, not dropped as LFE"), Audio::BS1770::MeanSquareToLufs(Sliding.GetMomentaryMeanSquare()), -23.f - 3.01f + 1.5f, 0.2f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterNonFiniteTest,
	"Audio.LoudnessMonitor.BlockMeter.NonFinite",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterNonFiniteTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	Audio::FLoudnessBlockMeter Meter(MakeArrayView({ EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight }), TestSampleRate);
	TArray<float> Buffer;
	Buffer.Init(0.1f, TestCallbackFrames * 2);

	int32 NumFlagged = 0;
	int32 NumClean = 0;
	bool bLastBlockFlagged = true;
	for (int32 Callback = 0; Callback < 300; ++Callback)
	{
		Buffer[0] = Callback == 50 ? NAN : 0.1f;
		Meter.ProcessAudio(Buffer, [&](const Audio::FLoudnessBlock& InBlock)
		{
			NumFlagged += InBlock.bHasNonFinite ? 1 : 0;
			NumClean += InBlock.bHasNonFinite ? 0 : 1;
			bLastBlockFlagged = InBlock.bHasNonFinite;
			TestTrue(TEXT("Energy stays finite"), FMath::IsFinite(InBlock.WeightedMeanSquare));
		});
	}
	TestTrue(TEXT("The non-finite sample and the overlapping results after it are flagged"), NumFlagged >= 1 && NumFlagged <= 3);
	TestFalse(TEXT("Blocks after the gap are measured again"), bLastBlockFlagged);
	TestTrue(TEXT("Most blocks are clean"), NumClean > 20);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessBlockMeterCostTest,
	"Audio.LoudnessMonitor.BlockMeter.Cost",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessBlockMeterCostTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessBlockMeterTestPrivate;
	// Reports render-thread cost for the widest common output layout; informational, not a pass/fail budget.
	const EAudioMixerChannel::Type ChannelTypes[] =
	{
		EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight, EAudioMixerChannel::FrontCenter, EAudioMixerChannel::LowFrequency,
		EAudioMixerChannel::SideLeft, EAudioMixerChannel::SideRight, EAudioMixerChannel::BackLeft, EAudioMixerChannel::BackRight
	};
	constexpr int32 NumChannels = UE_ARRAY_COUNT(ChannelTypes);
	constexpr int32 NumSeconds = 10;

	Audio::FLoudnessBlockMeter Meter(ChannelTypes, TestSampleRate);

	TArray<float> Buffer;
	Buffer.SetNumUninitialized(TestCallbackFrames * NumChannels);
	for (int32 SampleIndex = 0; SampleIndex < Buffer.Num(); ++SampleIndex)
	{
		Buffer[SampleIndex] = 0.25f * FMath::Sin(SampleIndex * 0.01f);
	}

	int32 NumBlocks = 0;
	const int32 NumCallbacks = NumSeconds * FMath::RoundToInt32(TestSampleRate / TestCallbackFrames);
	const double StartSec = FPlatformTime::Seconds();
	for (int32 Callback = 0; Callback < NumCallbacks; ++Callback)
	{
		Meter.ProcessAudio(Buffer, [&NumBlocks](const Audio::FLoudnessBlock&) { ++NumBlocks; });
	}
	const double ElapsedMs = (FPlatformTime::Seconds() - StartSec) * 1000.0;

	AddInfo(FString::Printf(TEXT("FLoudnessBlockMeter 8ch @ %.0f Hz: %.3f ms per second of audio (%.3f%% of one core)"),
		TestSampleRate, ElapsedMs / NumSeconds, ElapsedMs / (NumSeconds * 10.0)));

	Audio::FLoudnessBlockMeter SamplePeakMeter(ChannelTypes, TestSampleRate);
	SamplePeakMeter.SetTruePeakEnabled(false);
	const double SamplePeakStartSec = FPlatformTime::Seconds();
	for (int32 Callback = 0; Callback < NumCallbacks; ++Callback)
	{
		SamplePeakMeter.ProcessAudio(Buffer, [](const Audio::FLoudnessBlock&) {});
	}
	const double SamplePeakElapsedMs = (FPlatformTime::Seconds() - SamplePeakStartSec) * 1000.0;
	AddInfo(FString::Printf(TEXT("FLoudnessBlockMeter 8ch, true peak disabled: %.3f ms per second of audio (%.3f%% of one core)"),
		SamplePeakElapsedMs / NumSeconds, SamplePeakElapsedMs / (NumSeconds * 10.0)));

	// Comparison points for the cost of correcting loudness on platforms that cannot afford the full meter.
	auto ReportCost = [this, NumCallbacks](const TCHAR* InLabel, TFunctionRef<void()> InProcess)
	{
		const double ComparisonStartSec = FPlatformTime::Seconds();
		for (int32 Callback = 0; Callback < NumCallbacks; ++Callback)
		{
			InProcess();
		}
		const double ComparisonElapsedMs = (FPlatformTime::Seconds() - ComparisonStartSec) * 1000.0;
		AddInfo(FString::Printf(TEXT("%s 8ch: %.3f ms per second of audio (%.3f%% of one core)"), InLabel, ComparisonElapsedMs / NumSeconds, ComparisonElapsedMs / (NumSeconds * 10.0)));
	};

	TArray<float> Output;
	Output.SetNumUninitialized(Buffer.Num());

	Audio::FTruePeak TruePeak(NumChannels);
	ReportCost(TEXT("True peak (part of FLoudnessBlockMeter)"), [&]() { TruePeak.ProcessAudio(Buffer.GetData(), TestCallbackFrames, Output.GetData()); });

	Audio::FDynamicsProcessor Limiter;
	Limiter.Init(TestSampleRate, NumChannels);
	Limiter.SetProcessingMode(Audio::EDynamicsProcessingMode::Limiter);
	Limiter.SetThreshold(-1.f);
	Limiter.SetLookaheadMsec(3.f);
	Limiter.SetAttackTime(1.f);
	Limiter.SetReleaseTime(100.f);
	Limiter.SetPeakMode(Audio::EPeakMode::Peak);
	ReportCost(TEXT("FDynamicsProcessor limiter, peak detector, 3ms lookahead"), [&]() { Limiter.ProcessAudio(Buffer.GetData(), Buffer.Num(), Output.GetData()); });

	const float TrimGain = 0.4f;
	ReportCost(TEXT("Fixed gain trim"), [&]()
	{
		for (int32 SampleIndex = 0; SampleIndex < Buffer.Num(); ++SampleIndex)
		{
			Output[SampleIndex] = Buffer[SampleIndex] * TrimGain;
		}
	});
	// Read back so an optimizing compiler can't drop the timed work.
	TestTrue(TEXT("Trimmed output was produced"), Audio::ArrayMaxAbsValue(Output) > 0.f);
	// The analyzer needs one window of audio before its first block.
	TestTrue(TEXT("Ten blocks per second"), NumBlocks >= NumSeconds * 10 - 2 && NumBlocks <= NumSeconds * 10);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
