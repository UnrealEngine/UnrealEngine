// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoudnessMonitor.h"

#include "DSP/FloatArrayMath.h"
#include "ISubmixBufferListener.h"
#include "Sound/SoundSubmix.h"
#include "UObject/Package.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// Named so the helpers stay unique when unity builds combine the test files.
namespace LoudnessMonitorTestPrivate
{
	constexpr float TestSampleRate = 48000.f;
	constexpr int32 TestCallbackFrames = 480;
	constexpr float TestSampleRates[] = { 22050.f, 32000.f, 44100.f, 48000.f, 96000.f };
	// Not measured at a segment's start: the analyzer's first window, then the transition blocks that can mix in earlier audio.
	constexpr float SegmentStartExcludedSec = 0.3f;

	struct FMonitorHarness
	{
		const float SampleRate;
		Audio::FLoudnessMonitor Monitor;
		double Phase = 0.0;

		explicit FMonitorHarness(float InSampleRate = TestSampleRate)
			: SampleRate(InSampleRate)
			, Monitor(MakeArrayView({ EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight }), InSampleRate)
		{
		}

		// Checkpoints once per rendered second so the render block queue is drained the way the monitor's ticker would.
		void RenderSine(Audio::FLoudnessSegmentId InDrainSegment, float InAmplitudeDbfs, float InSeconds)
		{
			const float Amplitude = FMath::Pow(10.f, InAmplitudeDbfs / 20.f);
			const double PhaseIncrement = UE_DOUBLE_TWO_PI * 1000.0 / SampleRate;
			const int32 FramesPerSecond = FMath::RoundToInt32(SampleRate);

			TArray<float> Buffer;
			Buffer.SetNumUninitialized(TestCallbackFrames * 2);

			const int32 NumFrames = FMath::RoundToInt32(InSeconds * SampleRate);
			for (int32 FrameOffset = 0; FrameOffset < NumFrames; FrameOffset += TestCallbackFrames)
			{
				const int32 NumCallbackFrames = FMath::Min(TestCallbackFrames, NumFrames - FrameOffset);
				for (int32 Frame = 0; Frame < NumCallbackFrames; ++Frame)
				{
					const float Sample = Amplitude * static_cast<float>(FMath::Sin(Phase));
					Buffer[Frame * 2] = Sample;
					Buffer[Frame * 2 + 1] = Sample;
					Phase = FMath::Fmod(Phase + PhaseIncrement, UE_DOUBLE_TWO_PI);
				}
				Monitor.OnRenderExit(MakeArrayView(Buffer.GetData(), NumCallbackFrames * 2), 2, false);

				if ((FrameOffset + NumCallbackFrames) / FramesPerSecond != FrameOffset / FramesPerSecond)
				{
					Monitor.CheckpointSegment(InDrainSegment);
				}
			}
		}
	};

	// Overrides a console variable for the duration of a test and restores it afterwards, at its original priority.
	struct FScopedCVar
	{
		IConsoleVariable* CVar = nullptr;
		FString PreviousValue;
		EConsoleVariableFlags Priority = ECVF_SetByConsole;

		FScopedCVar(const TCHAR* InName, const TCHAR* InValue)
			: CVar(IConsoleManager::Get().FindConsoleVariable(InName))
		{
			check(CVar);
			PreviousValue = CVar->GetString();
			Priority = static_cast<EConsoleVariableFlags>(CVar->GetFlags() & ECVF_SetByMask);
			CVar->Set(InValue, Priority);
		}

		~FScopedCVar()
		{
			CVar->Set(*PreviousValue, Priority);
		}
	};

	struct FScopedLoudnessMonitorEnabled : FScopedCVar
	{
		explicit FScopedLoudnessMonitorEnabled(int32 InValue)
			: FScopedCVar(TEXT("au.LoudnessMonitor.Enabled"), InValue ? TEXT("1") : TEXT("0"))
		{
		}
	};

	// Keeps an injection mode left on by an earlier session from adding to the test signal.
#if UE_AUDIO_LOUDNESS_INJECTION
	struct FScopedNoInjection : FScopedCVar
	{
		FScopedNoInjection()
			: FScopedCVar(TEXT("au.LoudnessMonitor.Inject.Mode"), TEXT("0"))
		{
		}
	};
#else
	struct FScopedNoInjection
	{
	};
#endif // UE_AUDIO_LOUDNESS_INJECTION
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorSegmentTest,
	"Audio.LoudnessMonitor.Segment",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorSegmentTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FScopedNoInjection NoInjection;
	FScopedLoudnessMonitorEnabled Enabled(1);
	FMonitorHarness Harness;

	FLoudnessSegmentSettings Settings;
	Settings.JumpThresholdLu = 10.f;
	Settings.JumpFloorLufs = -20.f;
	const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment(Settings);
	if (!TestNotEqual(TEXT("Segment opened"), SegmentId, static_cast<FLoudnessSegmentId>(INDEX_NONE)))
	{
		return false;
	}

	Harness.RenderSine(SegmentId, -23.f, 10.f);

	const TOptional<FLoudnessSummary> Checkpoint = Harness.Monitor.CheckpointSegment(SegmentId);
	if (!TestTrue(TEXT("Checkpoint returns a summary"), Checkpoint.IsSet()))
	{
		return false;
	}
	TestEqual(TEXT("Segment still open after checkpoint"), Harness.Monitor.GetNumOpenSegments(), 1);

	Harness.RenderSine(SegmentId, -23.f, 10.f);

	const TOptional<FLoudnessSummary> Final = Harness.Monitor.EndSegment(SegmentId);
	if (!TestTrue(TEXT("End returns a summary"), Final.IsSet()))
	{
		return false;
	}

	TestNearlyEqual(TEXT("Measured time covers the whole segment"), Final->MeasuredSec, 20.f - SegmentStartExcludedSec, 0.15f);
	TestTrue(TEXT("Checkpoint is cumulative"), Final->MeasuredSec > Checkpoint->MeasuredSec);
	TestNearlyEqual(TEXT("Integrated loudness"), Final->IntegratedLufs.Get(BS1770::MinLufs), -23.f, 0.1f);
	TestNearlyEqual(TEXT("Loudness range of a steady tone"), Final->LoudnessRangeLu.Get(-1.f), 0.f, 0.2f);
	TestEqual(TEXT("No jumps in a steady tone"), Final->LoudnessJumpCount, 0);
	TestEqual(TEXT("Segment closed"), Harness.Monitor.GetNumOpenSegments(), 0);
	TestFalse(TEXT("Ended segment cannot be checkpointed"), Harness.Monitor.CheckpointSegment(SegmentId).IsSet());

	const int32 BucketIndex = FMath::FloorToInt32((-23.f - FLoudnessSummary::ShortTermHistogramMinLufs) / FLoudnessSummary::ShortTermHistogramBucketWidthLu);
	TestTrue(TEXT("Short-term histogram lands around the -23 LUFS bucket edge"), Final->ShortTermHistogramSec[BucketIndex - 1] + Final->ShortTermHistogramSec[BucketIndex] > 15.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorSampleRatesTest,
	"Audio.LoudnessMonitor.SampleRates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorSampleRatesTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FScopedNoInjection NoInjection;
	FScopedLoudnessMonitorEnabled Enabled(1);
	for (const float SampleRate : TestSampleRates)
	{
		FMonitorHarness Harness(SampleRate);
		const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
		Harness.RenderSine(SegmentId, -23.f, 10.f);
		const TOptional<FLoudnessSummary> Summary = Harness.Monitor.EndSegment(SegmentId);
		if (!TestTrue(*FString::Printf(TEXT("Summary at %.0f Hz"), SampleRate), Summary.IsSet()))
		{
			continue;
		}
		TestNearlyEqual(*FString::Printf(TEXT("Integrated at %.0f Hz"), SampleRate), Summary->IntegratedLufs.Get(BS1770::MinLufs), -23.f, 0.1f);
		TestNearlyEqual(*FString::Printf(TEXT("Max short-term at %.0f Hz"), SampleRate), Summary->MaxShortTermLufs, -23.f, 0.1f);
		TestNearlyEqual(*FString::Printf(TEXT("Measured time at %.0f Hz"), SampleRate), Summary->MeasuredSec, 10.f - SegmentStartExcludedSec, 0.15f);
		TestNearlyEqual(*FString::Printf(TEXT("Peak at %.0f Hz"), SampleRate), Summary->MaxPeakDb, -23.f, 0.5f);
	}
	return true;
}

#if ENABLE_LOW_LEVEL_MEM_TRACKER
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorMemoryTest,
	"Audio.LoudnessMonitor.Memory",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorMemoryTest::RunTest(const FString& Parameters)
{
	using namespace Audio;

	if (!FLowLevelMemTracker::IsEnabled())
	{
		AddInfo(TEXT("Skipped: needs -llm."));
		return true;
	}

	const auto GetTaggedBytes = []()
	{
		FLowLevelMemTracker::Get().UpdateStatsPerFrame();
		return FLowLevelMemTracker::Get().GetTagAmountForTracker(ELLMTracker::Default, LLM_TAG_NAME(Audio_LoudnessMonitor), ELLMTagSet::None);
	};
	const EAudioMixerChannel::Type SurroundTypes[] = { EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight, EAudioMixerChannel::FrontCenter,
		EAudioMixerChannel::LowFrequency, EAudioMixerChannel::BackLeft, EAudioMixerChannel::BackRight, EAudioMixerChannel::SideLeft, EAudioMixerChannel::SideRight };

	LoudnessMonitorTestPrivate::FScopedLoudnessMonitorEnabled Enabled(1);
	const int64 BaselineBytes = GetTaggedBytes();
	TUniquePtr<FLoudnessBlockMeter> Meter;
	{
		LLM_SCOPE_BYTAG(Audio_LoudnessMonitor);
		Meter = MakeUnique<FLoudnessBlockMeter>(SurroundTypes, 48000.f);
	}
	const int64 MeterBytes = GetTaggedBytes() - BaselineBytes;
	Meter.Reset();

	const int64 StereoBaselineBytes = GetTaggedBytes();
	{
		LLM_SCOPE_BYTAG(Audio_LoudnessMonitor);
		Meter = MakeUnique<FLoudnessBlockMeter>(MakeArrayView(SurroundTypes, 2), 48000.f);
	}
	const int64 StereoMeterBytes = GetTaggedBytes() - StereoBaselineBytes;
	Meter.Reset();

	const int64 MonitorBaselineBytes = GetTaggedBytes();
	TUniquePtr<FLoudnessMonitor> Monitor;
	{
		LLM_SCOPE_BYTAG(Audio_LoudnessMonitor);
		Monitor = MakeUnique<FLoudnessMonitor>(SurroundTypes, 48000.f);
	}
	const FLoudnessSegmentId SegmentId = Monitor->BeginSegment();
	const int64 TotalBytes = GetTaggedBytes() - MonitorBaselineBytes;
	Monitor->EndSegment(SegmentId);

	AddInfo(FString::Printf(TEXT("7.1 at 48 kHz with one segment: %.1f KB, of which the block meter (FLKFSAnalyzer and true peak) is %.1f KB (%.1f KB in stereo)."),
		TotalBytes / 1024.0, MeterBytes / 1024.0, StereoMeterBytes / 1024.0));
	TestTrue(TEXT("Monitor and one segment, beyond the block meter, stay under 100 KB"), TotalBytes - MeterBytes < 100 * 1024);
	return true;
}
#endif // ENABLE_LOW_LEVEL_MEM_TRACKER

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorUserGainTest,
	"Audio.LoudnessMonitor.UserGainCompensation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorUserGainTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FScopedNoInjection NoInjection;
	FScopedLoudnessMonitorEnabled Enabled(1);
	FMonitorHarness Harness;

	// Content mastered at -23 LUFS heard through a main volume of 0.5 (-6 dB) still reports -23 LUFS.
	const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
	Harness.Monitor.SetSegmentUserGain(SegmentId, 0.5f);
	Harness.RenderSine(SegmentId, -23.f - 6.0206f, 10.f);

	// Muted time is excluded rather than measured as silence.
	Harness.Monitor.SetSegmentUserGain(SegmentId, 0.f);
	Harness.RenderSine(SegmentId, -90.f, 5.f);

	const TOptional<FLoudnessSummary> Summary = Harness.Monitor.EndSegment(SegmentId);
	if (!TestTrue(TEXT("Summary"), Summary.IsSet()))
	{
		return false;
	}
	TestNearlyEqual(TEXT("Compensated integrated loudness"), Summary->IntegratedLufs.Get(BS1770::MinLufs), -23.f, 0.1f);
	TestNearlyEqual(TEXT("Muted time is excluded"), Summary->ExcludedSec, 5.f + SegmentStartExcludedSec, 0.15f);
	TestNearlyEqual(TEXT("Silent time not inflated by muted time"), Summary->SilentSec, 0.f, 0.01f);
	TestTrue(TEXT("Gain change recorded"), Summary->bUserGainChanged);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorJumpTest,
	"Audio.LoudnessMonitor.LoudnessJump",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorJumpTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FScopedNoInjection NoInjection;
	FScopedLoudnessMonitorEnabled Enabled(1);
	FMonitorHarness Harness;

	FLoudnessSegmentSettings Settings;
	Settings.JumpThresholdLu = 10.f;
	Settings.JumpFloorLufs = -20.f;
	Settings.JumpDebounceSec = 2.f;
	Settings.VeryLoudCeilingLufs = -10.f;
	const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment(Settings);
	Harness.RenderSine(SegmentId, -40.f, 5.f);
	Harness.RenderSine(SegmentId, -10.f, 1.f);
	Harness.RenderSine(SegmentId, -40.f, 5.f);
	Harness.RenderSine(SegmentId, -10.f, 1.f);

	const TOptional<FLoudnessSummary> Summary = Harness.Monitor.EndSegment(SegmentId);
	if (!TestTrue(TEXT("Summary"), Summary.IsSet()))
	{
		return false;
	}
	TestEqual(TEXT("One jump per blast"), Summary->LoudnessJumpCount, 2);
	TestTrue(TEXT("Largest jump approaches the 30 dB step"), Summary->MaxLoudnessJumpLu > 20.f);
	TestEqual(TEXT("Short blasts are jumps, not sustained loudness"), Summary->VeryLoudSec, 0.f);

	// Audio after silence (a loading screen, a menu) starts rather than jumps.
	FMonitorHarness SilenceHarness;
	const FLoudnessSegmentId SilenceSegment = SilenceHarness.Monitor.BeginSegment(Settings);
	SilenceHarness.RenderSine(SilenceSegment, -200.f, 5.f);
	SilenceHarness.RenderSine(SilenceSegment, -10.f, 1.f);
	const TOptional<FLoudnessSummary> SilenceSummary = SilenceHarness.Monitor.EndSegment(SilenceSegment);
	if (TestTrue(TEXT("Silence summary"), SilenceSummary.IsSet()))
	{
		TestEqual(TEXT("No jump out of silence"), SilenceSummary->LoudnessJumpCount, 0);
		TestTrue(TEXT("No jump size measured against silence"), SilenceSummary->MaxLoudnessJumpLu < 1.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorTransitionTest,
	"Audio.LoudnessMonitor.Transitions",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorTransitionTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FScopedNoInjection NoInjection;
	FScopedLoudnessMonitorEnabled Enabled(1);
	FMonitorHarness Harness;

	// Content at -23 LUFS throughout: the main volume drops to 0.5 halfway, which compensation must hide.
	const FLoudnessSegmentId GainSegment = Harness.Monitor.BeginSegment();
	Harness.RenderSine(GainSegment, -40.f, 10.f);

	// Opened while the first segment is measuring, so it must not inherit that segment's -40 LUFS history.
	FLoudnessSegmentSettings LateSettings;
	LateSettings.JumpThresholdLu = 10.f;
	LateSettings.JumpFloorLufs = -60.f;
	const FLoudnessSegmentId LateSegment = Harness.Monitor.BeginSegment(LateSettings);
	Harness.RenderSine(GainSegment, -23.f, 10.f);
	const float MeasuredBeforeGainSec = Harness.Monitor.CheckpointSegment(GainSegment).Get(FLoudnessSummary()).MeasuredSec;
	Harness.Monitor.SetSegmentUserGain(GainSegment, 0.5f);
	Harness.RenderSine(GainSegment, -23.f - 6.0206f, 10.f);

	const TOptional<FLoudnessSummary> Late = Harness.Monitor.EndSegment(LateSegment);
	const TOptional<FLoudnessSummary> Gain = Harness.Monitor.EndSegment(GainSegment);
	if (!TestTrue(TEXT("Summaries"), Late.IsSet() && Gain.IsSet()))
	{
		return false;
	}
	TestEqual(TEXT("A late segment does not see a jump from audio before it began"), Late->LoudnessJumpCount, 0);
	TestTrue(TEXT("A gain change does not rescale audio heard before it"), Gain->MaxShortTermLufs < -22.5f && Gain->MaxShortTermLufs > -24.f);
	TestTrue(TEXT("Audio after the gain change is measured"), Gain->MeasuredSec > MeasuredBeforeGainSec + 9.f);
	TestNearlyEqual(TEXT("Audio after the gain change is compensated"), Gain->IntegratedLufs.Get(BS1770::MinLufs), -23.f, 0.2f);

	// A device swap to another channel count is not measured with the old layout.
	FMonitorHarness SwapHarness;
	const FLoudnessSegmentId SwapSegment = SwapHarness.Monitor.BeginSegment();
	SwapHarness.RenderSine(SwapSegment, -23.f, 2.f);
	const float MeasuredBeforeSwapSec = SwapHarness.Monitor.CheckpointSegment(SwapSegment).Get(FLoudnessSummary()).MeasuredSec;
	TArray<float> SurroundBuffer;
	SurroundBuffer.Init(0.5f, TestCallbackFrames * 8);
	for (int32 Callback = 0; Callback < 100; ++Callback)
	{
		SwapHarness.Monitor.OnRenderExit(SurroundBuffer, 8, false);
	}
	const TOptional<FLoudnessSummary> Swap = SwapHarness.Monitor.EndSegment(SwapSegment);
	if (TestTrue(TEXT("Swap summary"), Swap.IsSet()))
	{
		TestTrue(TEXT("Audio was measured before the swap"), MeasuredBeforeSwapSec > 1.5f);
		TestNearlyEqual(TEXT("Mismatched buffers add no measured time"), Swap->MeasuredSec, MeasuredBeforeSwapSec, 0.01f);
		TestTrue(TEXT("Mismatched buffers count as excluded time"), Swap->ExcludedSec > 0.9f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorDisabledTest,
	"Audio.LoudnessMonitor.Disabled",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorDisabledTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FMonitorHarness Harness;
	{
		FScopedLoudnessMonitorEnabled Disabled(0);
		const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
		TestEqual(TEXT("No segment opens while disabled"), SegmentId, static_cast<FLoudnessSegmentId>(INDEX_NONE));
		Harness.RenderSine(SegmentId, -23.f, 3.f);
		TestFalse(TEXT("No live reading while disabled"), Harness.Monitor.GetLiveReading().IsSet());
	}

	FLoudnessSegmentId SegmentId = INDEX_NONE;
	{
		FScopedLoudnessMonitorEnabled Enabled(1);
		SegmentId = Harness.Monitor.BeginSegment();
		if (!TestNotEqual(TEXT("Segment opens while enabled"), SegmentId, static_cast<FLoudnessSegmentId>(INDEX_NONE)))
		{
			return false;
		}
		Harness.Monitor.BeginSegment();
		Harness.RenderSine(SegmentId, -23.f, 3.f);
	}

	FScopedLoudnessMonitorEnabled Disabled(0);
	TestFalse(TEXT("Disabling drops an open segment instead of reporting it"), Harness.Monitor.EndSegment(SegmentId).IsSet());
	TestEqual(TEXT("Disabling also drops segments that were not ended"), Harness.Monitor.GetNumOpenSegments(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorSubmixTapTest,
	"Audio.LoudnessMonitor.SubmixTap",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorSubmixTapTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FScopedNoInjection NoInjection;
	FScopedLoudnessMonitorEnabled Enabled(1);
	FMonitorHarness Harness;
	const USoundSubmix* TappedSubmix = NewObject<USoundSubmix>(GetTransientPackage());
	const USoundSubmix* OtherSubmix = NewObject<USoundSubmix>(GetTransientPackage());
	const TSharedRef<ISubmixBufferListener> Tap = Harness.Monitor.GetSubmixTap();
	Harness.Monitor.SetMeasuredSubmixTap(TappedSubmix);
	TestTrue(TEXT("Submix tap selected"), Harness.Monitor.IsMeasuringSubmixTap());

	// The final output is loud (stands in for game audio plus voice chat); the tapped submix carries -23 dBFS.
	const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
	const float SubmixAmplitude = FMath::Pow(10.f, -23.f / 20.f);
	const double PhaseIncrement = UE_DOUBLE_TWO_PI * 1000.0 / TestSampleRate;
	double Phase = 0.0;
	TArray<float> SubmixBuffer;
	SubmixBuffer.SetNumUninitialized(TestCallbackFrames * 2);
	TArray<float> OutputBuffer;
	OutputBuffer.Init(0.5f, TestCallbackFrames * 2);
	TArray<float> OtherSubmixBuffer;
	OtherSubmixBuffer.Init(0.5f, TestCallbackFrames * 2);

	const int32 CallbacksPerSecond = FMath::RoundToInt32(TestSampleRate / TestCallbackFrames);
	for (int32 Callback = 0; Callback < CallbacksPerSecond * 10; ++Callback)
	{
		for (int32 Frame = 0; Frame < TestCallbackFrames; ++Frame)
		{
			const float Sample = SubmixAmplitude * static_cast<float>(FMath::Sin(Phase));
			SubmixBuffer[Frame * 2] = Sample;
			SubmixBuffer[Frame * 2 + 1] = Sample;
			Phase = FMath::Fmod(Phase + PhaseIncrement, UE_DOUBLE_TWO_PI);
		}
		Tap->OnNewSubmixBuffer(TappedSubmix, SubmixBuffer.GetData(), SubmixBuffer.Num(), 2, static_cast<int32>(TestSampleRate), 0.0);
		Tap->OnNewSubmixBuffer(OtherSubmix, OtherSubmixBuffer.GetData(), OtherSubmixBuffer.Num(), 2, static_cast<int32>(TestSampleRate), 0.0);
		Harness.Monitor.OnRenderExit(OutputBuffer, 2, false);
		if ((Callback + 1) % CallbacksPerSecond == 0)
		{
			Harness.Monitor.CheckpointSegment(SegmentId);
		}
	}

	// Buffers with a different channel count than the device are rejected rather than misweighted.
	TArray<float> SurroundBuffer;
	SurroundBuffer.Init(0.5f, TestCallbackFrames * 6);
	for (int32 Callback = 0; Callback < CallbacksPerSecond; ++Callback)
	{
		Tap->OnNewSubmixBuffer(TappedSubmix, SurroundBuffer.GetData(), SurroundBuffer.Num(), 6, static_cast<int32>(TestSampleRate), 0.0);
	}

	const TOptional<FLoudnessSummary> Summary = Harness.Monitor.EndSegment(SegmentId);
	if (!TestTrue(TEXT("Summary"), Summary.IsSet()))
	{
		return false;
	}
	TestNearlyEqual(TEXT("Measures the tapped submix, not the final output or another submix"), Summary->IntegratedLufs.Get(BS1770::MinLufs), -23.f, 0.1f);
	TestNearlyEqual(TEXT("Measured time comes from submix buffers only"), Summary->MeasuredSec, 10.f - SegmentStartExcludedSec, 0.15f);

	// A selected submix that never delivers (not loaded, or not yet registered) leaves its render time excluded rather than lost.
	FMonitorHarness SilentTapHarness;
	SilentTapHarness.Monitor.SetMeasuredSubmixTap(TappedSubmix);
	const FLoudnessSegmentId SilentTapSegment = SilentTapHarness.Monitor.BeginSegment();
	TArray<float> Output;
	Output.Init(0.1f, TestCallbackFrames * 2);
	for (int32 Callback = 0; Callback < CallbacksPerSecond * 2; ++Callback)
	{
		SilentTapHarness.Monitor.OnRenderExit(Output, 2, false);
	}
	const TOptional<FLoudnessSummary> SilentTap = SilentTapHarness.Monitor.EndSegment(SilentTapSegment);
	if (TestTrue(TEXT("Silent tap summary"), SilentTap.IsSet()))
	{
		TestEqual(TEXT("Nothing measured without tap buffers"), SilentTap->MeasuredSec, 0.f);
		TestNearlyEqual(TEXT("Render time without tap buffers is excluded"), SilentTap->ExcludedSec, 2.f, 0.15f);
	}
	return true;
}

#if UE_AUDIO_LOUDNESS_INJECTION
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoudnessMonitorInjectTest,
	"Audio.LoudnessMonitor.Inject",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLoudnessMonitorInjectTest::RunTest(const FString& Parameters)
{
	using namespace LoudnessMonitorTestPrivate;
	using namespace Audio;

	FScopedLoudnessMonitorEnabled Enabled(1);
	FScopedCVar Level(TEXT("au.LoudnessMonitor.Inject.LevelDbfs"), TEXT("-20"));
	FScopedCVar Frequency(TEXT("au.LoudnessMonitor.Inject.FrequencyHz"), TEXT("1000"));

	{
		// Meter-only injection: the meter reads the test signal, the output stays silent.
		FScopedCVar Mode(TEXT("au.LoudnessMonitor.Inject.Mode"), TEXT("1"));
		FScopedCVar Audible(TEXT("au.LoudnessMonitor.Inject.Audible"), TEXT("0"));
		FMonitorHarness Harness;
		const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
		Harness.RenderSine(SegmentId, -200.f, 10.f);

		TArray<float> Silence;
		Silence.SetNumZeroed(TestCallbackFrames * 2);
		Harness.Monitor.OnRenderExit(Silence, 2, false);
		TestEqual(TEXT("Meter-only injection leaves the output untouched"), Audio::ArrayMaxAbsValue(Silence), 0.f);

		const TOptional<FLoudnessSummary> Summary = Harness.Monitor.EndSegment(SegmentId);
		if (TestTrue(TEXT("Summary"), Summary.IsSet()))
		{
			TestNearlyEqual(TEXT("Injected sine reads its level"), Summary->IntegratedLufs.Get(BS1770::MinLufs), -20.f, 0.2f);
			TestTrue(TEXT("Injected segment is synthetic"), Summary->bIsSynthetic);
		}
	}

	{
		FScopedCVar Mode(TEXT("au.LoudnessMonitor.Inject.Mode"), TEXT("1"));
		FScopedCVar Audible(TEXT("au.LoudnessMonitor.Inject.Audible"), TEXT("1"));
		FMonitorHarness Harness;
		TArray<float> Buffer;
		Buffer.SetNumZeroed(TestCallbackFrames * 2);
		Harness.Monitor.OnRenderExit(Buffer, 2, false);
		TestEqual(TEXT("No injection while nothing is measured"), Audio::ArrayMaxAbsValue(Buffer), 0.f);

		const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
		Harness.Monitor.OnRenderExit(Buffer, 2, false);
		TestTrue(TEXT("Audible injection reaches the output while measuring"), Audio::ArrayMaxAbsValue(Buffer) > 0.05f);
		Harness.Monitor.EndSegment(SegmentId);
	}

	{
		// Bursts at 0, 6, 12 and 18s over a quiet bed. The first has no 3s of history to jump from, so three jumps.
		FScopedCVar Mode(TEXT("au.LoudnessMonitor.Inject.Mode"), TEXT("3"));
		FScopedCVar Audible(TEXT("au.LoudnessMonitor.Inject.Audible"), TEXT("0"));
		FScopedCVar BurstLevel(TEXT("au.LoudnessMonitor.Inject.LevelDbfs"), TEXT("-8"));
		FScopedCVar BurstOn(TEXT("au.LoudnessMonitor.Inject.BurstOnSec"), TEXT("1"));
		FScopedCVar BurstPeriod(TEXT("au.LoudnessMonitor.Inject.BurstPeriodSec"), TEXT("6"));
		FScopedCVar JumpThreshold(TEXT("au.LoudnessMonitor.JumpThresholdLu"), TEXT("10"));
		FScopedCVar JumpFloor(TEXT("au.LoudnessMonitor.JumpFloorLufs"), TEXT("-20"));
		FScopedCVar JumpDebounce(TEXT("au.LoudnessMonitor.JumpDebounceSec"), TEXT("2"));
		FMonitorHarness Harness;
		const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
		Harness.RenderSine(SegmentId, -40.f, 20.f);
		const TOptional<FLoudnessSummary> Summary = Harness.Monitor.EndSegment(SegmentId);
		if (TestTrue(TEXT("Summary"), Summary.IsSet()))
		{
			TestEqual(TEXT("One jump per burst after the first"), Summary->LoudnessJumpCount, 3);
		}
	}

	{
		FScopedCVar Mode(TEXT("au.LoudnessMonitor.Inject.Mode"), TEXT("0"));
		FMonitorHarness Harness;
		const FLoudnessSegmentId SegmentId = Harness.Monitor.BeginSegment();
		Harness.RenderSine(SegmentId, -23.f, 5.f);
		const TOptional<FLoudnessSummary> Summary = Harness.Monitor.EndSegment(SegmentId);
		if (TestTrue(TEXT("Summary without injection"), Summary.IsSet()))
		{
			TestFalse(TEXT("No injection, not synthetic"), Summary->bIsSynthetic);
		}
	}
	return true;
}
#endif // UE_AUDIO_LOUDNESS_INJECTION

#endif // WITH_DEV_AUTOMATION_TESTS
