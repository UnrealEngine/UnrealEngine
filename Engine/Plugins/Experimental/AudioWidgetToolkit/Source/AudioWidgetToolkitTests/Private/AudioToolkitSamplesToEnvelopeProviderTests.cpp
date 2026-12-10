// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/MaxElement.h"
#include "DataProviders/AudioToolkitSamplesToEnvelopeProvider.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Utils/AudioToolkitMeterBallistics.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate
{
	using namespace UE::Audio::WidgetToolkit;

	FAudioToolkitFixedSampledSequenceView MakeView(TConstArrayView<float> InSamples, uint32 InNumChannels)
	{
		return FAudioToolkitFixedSampledSequenceView{
			.SampleData    = InSamples,
			.NumDimensions = InNumChannels,
			.SampleRate    = 48000 };
	}

	// Delivers one window and returns the levels and peaks it reduces to. Attack and release of 0 jump straight to each
	// reading, so the result is the reduction alone, free of the wall-clock time step.
	FAudioToolkitMeterChannelLevels ComputeLevels(EAudioToolkitEnvelopeChannelMode InChannelMode, EAudioToolkitMeterEnvelopeMode InMode, TConstArrayView<float> InSamples, uint32 InNumChannels)
	{
		FAudioToolkitSamplesToEnvelopeProvider Provider;
		Provider.SetChannelMode(InChannelMode);
		Provider.SetEnvelopeSettings(FAudioToolkitMeterEnvelopeSettings{
			.Mode          = InMode,
			.AttackTimeMs  = 0.0f,
			.ReleaseTimeMs = 0.0f });

		Provider.SetData(MakeView(InSamples, InNumChannels));

		return Provider.GetLatestData();
	}

	// The combined level of one window; -1, outside every level's 0..1, when the provider delivers anything but exactly one entry.
	float ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode InMode, TConstArrayView<float> InSamples, uint32 InNumChannels)
	{
		const FAudioToolkitMeterChannelLevels Levels = ComputeLevels(EAudioToolkitEnvelopeChannelMode::Combined, InMode, InSamples, InNumChannels);

		return Levels.Levels.Num() == 1 ? Levels.Levels[0] : -1.0f;
	}
}

// Peak: the largest absolute sample over the window, from whichever channel holds it, negative samples included.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopePeakTest, "AudioWidgetToolkit.SamplesToEnvelope.Peak", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopePeakTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	// Stereo frames (L, R): the loudest sample is the left channel's -0.9.
	const float Stereo[] = { 0.1f, -0.2f, 0.5f, 0.3f, -0.9f, 0.1f };

	const FAudioToolkitMeterChannelLevels Levels = ComputeLevels(EAudioToolkitEnvelopeChannelMode::Combined, EAudioToolkitMeterEnvelopeMode::Peak, Stereo, 2);

	if (TestEqual(TEXT("Combined delivers one level"), Levels.Levels.Num(), 1) && TestEqual(TEXT("Combined delivers one peak"), Levels.Peaks.Num(), 1))
	{
		TestEqual(TEXT("Largest absolute sample across channels"), Levels.Levels[0], 0.9f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Peak starts at the level"), Levels.Peaks[0], 0.9f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// RMS: the root mean square of each channel, then the loudest channel.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeRmsTest, "AudioWidgetToolkit.SamplesToEnvelope.RMS", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeRmsTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	const float Constant[] = { 0.5f, 0.5f, 0.5f, 0.5f };
	const float Alternating[] = { 0.6f, -0.8f };

	TestEqual(TEXT("A constant signal is its own RMS"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::RMS, Constant, 1), 0.5f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("RMS of 0.6 and -0.8 is sqrt(0.5)"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::RMS, Alternating, 1), FMath::Sqrt(0.5f), UE_KINDA_SMALL_NUMBER);

	// Stereo frames (L, R): left is a constant 0.2, right alternates +-0.6, so the right channel's RMS of 0.6 wins.
	const float Stereo[] = { 0.2f, 0.6f, 0.2f, -0.6f, 0.2f, 0.6f, 0.2f, -0.6f };

	TestEqual(TEXT("Loudest channel's RMS"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::RMS, Stereo, 2), 0.6f, UE_KINDA_SMALL_NUMBER);

	// One full-scale sample in four: the peak is 1, the RMS only 0.5.
	const float Impulse[] = { 1.0f, 0.0f, 0.0f, 0.0f };

	TestEqual(TEXT("Impulse peak"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::Peak, Impulse, 1), 1.0f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Impulse RMS"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::RMS, Impulse, 1), 0.5f, UE_KINDA_SMALL_NUMBER);

	return true;
}

// Ceiling: levels above full scale are capped at 1, the meter's 0..1 contract.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeCeilingTest, "AudioWidgetToolkit.SamplesToEnvelope.Ceiling", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeCeilingTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	const float Hot[] = { 2.0f, -2.0f };

	TestEqual(TEXT("Peak above full scale is capped"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::Peak, Hot, 1), 1.0f);
	TestEqual(TEXT("RMS above full scale is capped"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::RMS, Hot, 1), 1.0f);

	return true;
}

// Partial and empty windows: only whole frames count, and a window without one reads as silence.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeWindowEdgesTest, "AudioWidgetToolkit.SamplesToEnvelope.WindowEdges", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeWindowEdgesTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	// Two stereo frames plus a trailing 0.9 that does not complete a frame.
	const float PartialFrame[] = { 0.1f, 0.2f, 0.3f, 0.4f, 0.9f };
	const float OneSample[] = { 0.7f };

	TestEqual(TEXT("A trailing partial frame is ignored"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::Peak, PartialFrame, 2), 0.4f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Fewer samples than channels is silence"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::Peak, OneSample, 2), 0.0f);
	TestEqual(TEXT("Zero channels is silence"), ComputeCombinedLevel(EAudioToolkitMeterEnvelopeMode::RMS, OneSample, 0), 0.0f);

	// The combined meter always has its one bar, so an empty window delivers one silent entry rather than none.
	const FAudioToolkitMeterChannelLevels EmptyLevels = ComputeLevels(EAudioToolkitEnvelopeChannelMode::Combined, EAudioToolkitMeterEnvelopeMode::RMS, TConstArrayView<float>(), 1);

	if (TestEqual(TEXT("An empty window delivers one level"), EmptyLevels.Levels.Num(), 1) && TestEqual(TEXT("An empty window delivers one peak"), EmptyLevels.Peaks.Num(), 1))
	{
		TestEqual(TEXT("An empty window is a silent level"), EmptyLevels.Levels[0], 0.0f);
		TestEqual(TEXT("An empty window is a silent peak"), EmptyLevels.Peaks[0], 0.0f);
	}

	return true;
}

// Easing coefficient: the one-pole step shared by the envelope's attack/release and the peak fall.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeEasingCoefficientTest, "AudioWidgetToolkit.SamplesToEnvelope.EasingCoefficient", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeEasingCoefficientTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	TestEqual(TEXT("One time constant covers 1 - 1/e"), MeterBallistics::ComputeEasingCoefficient(0.1f, 100.0f), 1.0f - FMath::Exp(-1.0f), UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("No time passing covers nothing"), MeterBallistics::ComputeEasingCoefficient(0.0f, 100.0f), 0.0f);
	TestEqual(TEXT("A time constant of 0 jumps"), MeterBallistics::ComputeEasingCoefficient(0.05f, 0.0f), 1.0f);
	TestEqual(TEXT("A negative time constant jumps"), MeterBallistics::ComputeEasingCoefficient(0.05f, -10.0f), 1.0f);

	return true;
}

// Attack/release: a rising level eases with the attack time, a falling level with the release time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeAttackReleaseTest, "AudioWidgetToolkit.SamplesToEnvelope.AttackRelease", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeAttackReleaseTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	constexpr float DeltaSeconds  = 0.01f;
	constexpr float AttackTimeMs  = 10.0f;
	constexpr float ReleaseTimeMs = 100.0f;

	// 10 ms is one attack time constant but a tenth of a release time constant; a fall from 1 to 0 keeps exp(-0.1).
	const float ExpectedRise = 1.0f - FMath::Exp(-1.0f);
	const float ExpectedFall = FMath::Exp(-0.1f);

	TestEqual(TEXT("Rising uses the attack time"), MeterBallistics::ApplyAttackRelease(0.0f, 1.0f, DeltaSeconds, AttackTimeMs, ReleaseTimeMs), ExpectedRise, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Falling uses the release time"), MeterBallistics::ApplyAttackRelease(1.0f, 0.0f, DeltaSeconds, AttackTimeMs, ReleaseTimeMs), ExpectedFall, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("A level at the target stays"), MeterBallistics::ApplyAttackRelease(0.5f, 0.5f, DeltaSeconds, AttackTimeMs, ReleaseTimeMs), 0.5f);
	TestEqual(TEXT("Zero attack jumps up"), MeterBallistics::ApplyAttackRelease(0.0f, 0.8f, DeltaSeconds, 0.0f, ReleaseTimeMs), 0.8f);
	TestEqual(TEXT("Zero release jumps down"), MeterBallistics::ApplyAttackRelease(0.8f, 0.1f, DeltaSeconds, AttackTimeMs, 0.0f), 0.1f);

	return true;
}

// Each channel gets its own level, RMS or peak, and its held peak starts at that level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopePerChannelLevelsTest, "AudioWidgetToolkit.SamplesToEnvelope.PerChannelLevels", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopePerChannelLevelsTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	// Stereo frames (L, R): left is a constant 0.2, right alternates +-0.6.
	const float SteadyStereo[] = { 0.2f, 0.6f, 0.2f, -0.6f, 0.2f, 0.6f, 0.2f, -0.6f };

	const FAudioToolkitMeterChannelLevels RmsLevels = ComputeLevels(EAudioToolkitEnvelopeChannelMode::PerChannel, EAudioToolkitMeterEnvelopeMode::RMS, SteadyStereo, 2);

	if (TestEqual(TEXT("One RMS level per channel"), RmsLevels.Levels.Num(), 2) && TestEqual(TEXT("One peak per channel"), RmsLevels.Peaks.Num(), 2))
	{
		TestEqual(TEXT("Left RMS"), RmsLevels.Levels[0], 0.2f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Right RMS"), RmsLevels.Levels[1], 0.6f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Left peak starts at its level"), RmsLevels.Peaks[0], 0.2f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Right peak starts at its level"), RmsLevels.Peaks[1], 0.6f, UE_KINDA_SMALL_NUMBER);
	}

	// Stereo frames (L, R): left holds the loudest sample, -0.9; right peaks at 0.3.
	const float PeakyStereo[] = { 0.1f, -0.2f, 0.5f, 0.3f, -0.9f, 0.1f };

	const FAudioToolkitMeterChannelLevels PeakLevels = ComputeLevels(EAudioToolkitEnvelopeChannelMode::PerChannel, EAudioToolkitMeterEnvelopeMode::Peak, PeakyStereo, 2);

	if (TestEqual(TEXT("One peak level per channel"), PeakLevels.Levels.Num(), 2))
	{
		TestEqual(TEXT("Left peak level"), PeakLevels.Levels[0], 0.9f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Right peak level"), PeakLevels.Levels[1], 0.3f, UE_KINDA_SMALL_NUMBER);
	}

	// A hot channel is capped at 1, the meter's 0..1 contract, without touching the other one.
	const float HotLeft[] = { 1.5f, 0.5f };

	const FAudioToolkitMeterChannelLevels CappedLevels = ComputeLevels(EAudioToolkitEnvelopeChannelMode::PerChannel, EAudioToolkitMeterEnvelopeMode::Peak, HotLeft, 2);

	if (TestEqual(TEXT("One capped level per channel"), CappedLevels.Levels.Num(), 2))
	{
		TestEqual(TEXT("Hot channel capped at full scale"), CappedLevels.Levels[0], 1.0f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Quiet channel untouched"), CappedLevels.Levels[1], 0.5f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// The loudest channel's per-channel level equals the combined level of the same window, in both modes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeMatchesCombinedTest, "AudioWidgetToolkit.SamplesToEnvelope.MatchesCombined", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeMatchesCombinedTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	// Three channels with different shapes: a constant, an alternation, and an impulse.
	const float Window[] = { 0.3f, 0.5f, 0.0f, 0.3f, -0.5f, 0.8f, 0.3f, 0.5f, 0.0f, 0.3f, -0.5f, 0.0f };

	for (const EAudioToolkitMeterEnvelopeMode Mode : { EAudioToolkitMeterEnvelopeMode::RMS, EAudioToolkitMeterEnvelopeMode::Peak })
	{
		const FAudioToolkitMeterChannelLevels ChannelLevels = ComputeLevels(EAudioToolkitEnvelopeChannelMode::PerChannel, Mode, Window, 3);
		const float* const LoudestChannelLevel = Algo::MaxElement(ChannelLevels.Levels);
		const FString ModeName = Mode == EAudioToolkitMeterEnvelopeMode::RMS ? TEXT("RMS") : TEXT("Peak");

		if (TestNotNull(FString::Printf(TEXT("%s: channel levels delivered"), *ModeName), LoudestChannelLevel))
		{
			TestEqual(FString::Printf(TEXT("%s: loudest channel matches the combined level"), *ModeName), *LoudestChannelLevel, ComputeCombinedLevel(Mode, Window, 3), UE_KINDA_SMALL_NUMBER);
		}
	}

	return true;
}

// Per channel, a new channel count restarts every channel from silence; an empty window keeps the channels.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeChannelCountTest, "AudioWidgetToolkit.SamplesToEnvelope.ChannelCountChange", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeChannelCountTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	// A slow release keeps a level up across back-to-back deliveries, so only a restart brings it down to 0.
	FAudioToolkitSamplesToEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(FAudioToolkitMeterEnvelopeSettings{
		.Mode          = EAudioToolkitMeterEnvelopeMode::Peak,
		.AttackTimeMs  = 0.0f,
		.ReleaseTimeMs = 10000.0f });

	const float LoudStereo[] = { 0.8f, 0.8f };
	const float SilentSurround[] = { 0.0f, 0.0f, 0.0f };

	Provider.SetData(MakeView(LoudStereo, 2));
	Provider.SetData(MakeView(SilentSurround, 3));

	const FAudioToolkitMeterChannelLevels& Levels = Provider.GetLatestData();

	if (TestEqual(TEXT("Levels follow the new channel count"), Levels.Levels.Num(), 3) && TestEqual(TEXT("Peaks follow the new channel count"), Levels.Peaks.Num(), 3))
	{
		for (int32 ChannelIndex = 0; ChannelIndex < 3; ++ChannelIndex)
		{
			TestEqual(FString::Printf(TEXT("Channel %d level restarts from silence"), ChannelIndex), Levels.Levels[ChannelIndex], 0.0f);
			TestEqual(FString::Printf(TEXT("Channel %d peak restarts from silence"), ChannelIndex), Levels.Peaks[ChannelIndex], 0.0f);
		}
	}

	Provider.SetData(FAudioToolkitFixedSampledSequenceView());

	TestEqual(TEXT("An empty window keeps the channels"), Provider.GetLatestData().Levels.Num(), 3);

	Provider.Reset();

	TestEqual(TEXT("Reset drops the channels"), Provider.GetLatestData().Levels.Num(), 0);

	return true;
}

// Combined keeps its one level across a change of source channel count, so a stereo-to-surround switch does not drop it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeCombinedChannelCountTest, "AudioWidgetToolkit.SamplesToEnvelope.CombinedKeepsLevelAcrossChannelCount", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeCombinedChannelCountTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	// The envelope steps by wall-clock time, so a release of an hour keeps the level up even if the run pauses between
	// the deliveries; only a restart would bring it down.
	FAudioToolkitSamplesToEnvelopeProvider Provider;
	Provider.SetEnvelopeSettings(FAudioToolkitMeterEnvelopeSettings{
		.Mode          = EAudioToolkitMeterEnvelopeMode::Peak,
		.AttackTimeMs  = 0.0f,
		.ReleaseTimeMs = 3600000.0f });

	const float LoudStereo[] = { 0.8f, 0.8f };
	const float SilentSurround[] = { 0.0f, 0.0f, 0.0f };

	Provider.SetData(MakeView(LoudStereo, 2));
	Provider.SetData(MakeView(SilentSurround, 3));

	const FAudioToolkitMeterChannelLevels& Levels = Provider.GetLatestData();

	if (TestEqual(TEXT("Combined keeps one level"), Levels.Levels.Num(), 1))
	{
		TestTrue(TEXT("The level releases from where it was instead of restarting"), Levels.Levels[0] > 0.5f);
	}

	return true;
}

// A mode change restarts from silence; setting the current mode again changes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitSamplesToEnvelopeModeSwitchTest, "AudioWidgetToolkit.SamplesToEnvelope.ModeSwitchRestarts", AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitSamplesToEnvelopeModeSwitchTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitSamplesToEnvelopeProviderTestsPrivate;

	// A slow release keeps a level up across back-to-back deliveries, so only a restart brings it down to 0.
	FAudioToolkitSamplesToEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(FAudioToolkitMeterEnvelopeSettings{
		.Mode          = EAudioToolkitMeterEnvelopeMode::Peak,
		.AttackTimeMs  = 0.0f,
		.ReleaseTimeMs = 10000.0f });

	const float LoudStereo[] = { 0.8f, 0.8f };
	const float SilentStereo[] = { 0.0f, 0.0f };

	Provider.SetData(MakeView(LoudStereo, 2));
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::Combined);

	TestEqual(TEXT("A mode change drops the channels"), Provider.GetLatestData().Levels.Num(), 0);

	Provider.SetData(MakeView(SilentStereo, 2));

	const FAudioToolkitMeterChannelLevels& Levels = Provider.GetLatestData();

	if (TestEqual(TEXT("Combined delivers one level after the switch"), Levels.Levels.Num(), 1))
	{
		TestEqual(TEXT("The level restarts from silence"), Levels.Levels[0], 0.0f);
	}

	Provider.SetData(MakeView(LoudStereo, 2));
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::Combined);

	if (TestEqual(TEXT("Setting the current mode keeps the level"), Provider.GetLatestData().Levels.Num(), 1))
	{
		TestEqual(TEXT("Setting the current mode keeps its value"), Provider.GetLatestData().Levels[0], 0.8f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

#undef AUDIO_TOOLKIT_SAMPLES_TO_ENVELOPE_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
