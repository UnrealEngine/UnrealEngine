// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataProviders/AudioToolkitMeterEnvelopeProvider.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Utils/AudioToolkitMeterBallistics.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace AudioToolkitMeterEnvelopeProviderTestsPrivate
{
	using namespace UE::Audio::WidgetToolkit;

	// Delivers one window and returns the level it reduces to. Attack and release of 0 jump straight to each reading,
	// so the result is the reduction alone, free of the wall-clock time step.
	float ComputeLevel(EAudioToolkitMeterEnvelopeMode InMode, TConstArrayView<float> InSamples, uint32 InNumChannels)
	{
		FAudioToolkitMeterEnvelopeProvider Provider;
		Provider.SetEnvelopeSettings(FAudioToolkitMeterEnvelopeSettings{
			.Mode          = InMode,
			.AttackTimeMs  = 0.0f,
			.ReleaseTimeMs = 0.0f });

		Provider.SetData(FAudioToolkitFixedSampledSequenceView{
			.SampleData    = InSamples,
			.NumDimensions = InNumChannels,
			.SampleRate    = 48000 });

		return Provider.GetLatestData();
	}
}

// Peak: the largest absolute sample over the window, from whichever channel holds it, negative samples included.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterEnvelopePeakTest, "AudioWidgetToolkit.MeterEnvelope.Peak", AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitMeterEnvelopePeakTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterEnvelopeProviderTestsPrivate;

	// Stereo frames (L, R): the loudest sample is the left channel's -0.9.
	const float Stereo[] = { 0.1f, -0.2f, 0.5f, 0.3f, -0.9f, 0.1f };

	TestEqual(TEXT("Largest absolute sample across channels"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::Peak, Stereo, 2), 0.9f, UE_KINDA_SMALL_NUMBER);

	return true;
}

// RMS: the root mean square of each channel, then the loudest channel.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterEnvelopeRmsTest, "AudioWidgetToolkit.MeterEnvelope.RMS", AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitMeterEnvelopeRmsTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterEnvelopeProviderTestsPrivate;

	const float Constant[] = { 0.5f, 0.5f, 0.5f, 0.5f };
	const float Alternating[] = { 0.6f, -0.8f };

	TestEqual(TEXT("A constant signal is its own RMS"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::RMS, Constant, 1), 0.5f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("RMS of 0.6 and -0.8 is sqrt(0.5)"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::RMS, Alternating, 1), FMath::Sqrt(0.5f), UE_KINDA_SMALL_NUMBER);

	// Stereo frames (L, R): left is a constant 0.2, right alternates +-0.6, so the right channel's RMS of 0.6 wins.
	const float Stereo[] = { 0.2f, 0.6f, 0.2f, -0.6f, 0.2f, 0.6f, 0.2f, -0.6f };

	TestEqual(TEXT("Loudest channel's RMS"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::RMS, Stereo, 2), 0.6f, UE_KINDA_SMALL_NUMBER);

	// One full-scale sample in four: the peak is 1, the RMS only 0.5.
	const float Impulse[] = { 1.0f, 0.0f, 0.0f, 0.0f };

	TestEqual(TEXT("Impulse peak"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::Peak, Impulse, 1), 1.0f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Impulse RMS"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::RMS, Impulse, 1), 0.5f, UE_KINDA_SMALL_NUMBER);

	return true;
}

// Ceiling: levels above full scale are capped at 1, the meter's 0..1 contract.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterEnvelopeCeilingTest, "AudioWidgetToolkit.MeterEnvelope.Ceiling", AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitMeterEnvelopeCeilingTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterEnvelopeProviderTestsPrivate;

	const float Hot[] = { 2.0f, -2.0f };

	TestEqual(TEXT("Peak above full scale is capped"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::Peak, Hot, 1), 1.0f);
	TestEqual(TEXT("RMS above full scale is capped"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::RMS, Hot, 1), 1.0f);

	return true;
}

// Partial and empty windows: only whole frames count, and a window without one reads as silence.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterEnvelopeWindowEdgesTest, "AudioWidgetToolkit.MeterEnvelope.WindowEdges", AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitMeterEnvelopeWindowEdgesTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterEnvelopeProviderTestsPrivate;

	// Two stereo frames plus a trailing 0.9 that does not complete a frame.
	const float PartialFrame[] = { 0.1f, 0.2f, 0.3f, 0.4f, 0.9f };
	const float OneSample[] = { 0.7f };

	TestEqual(TEXT("A trailing partial frame is ignored"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::Peak, PartialFrame, 2), 0.4f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Fewer samples than channels is silence"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::Peak, OneSample, 2), 0.0f);
	TestEqual(TEXT("Zero channels is silence"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::RMS, OneSample, 0), 0.0f);
	TestEqual(TEXT("An empty window is silence"), ComputeLevel(EAudioToolkitMeterEnvelopeMode::RMS, TConstArrayView<float>(), 1), 0.0f);

	return true;
}

// Easing coefficient: the one-pole step shared by the envelope's attack/release and the peak fall.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterEnvelopeEasingCoefficientTest, "AudioWidgetToolkit.MeterEnvelope.EasingCoefficient", AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitMeterEnvelopeEasingCoefficientTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	TestEqual(TEXT("One time constant covers 1 - 1/e"), MeterBallistics::ComputeEasingCoefficient(0.1f, 100.0f), 1.0f - FMath::Exp(-1.0f), UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("No time passing covers nothing"), MeterBallistics::ComputeEasingCoefficient(0.0f, 100.0f), 0.0f);
	TestEqual(TEXT("A time constant of 0 jumps"), MeterBallistics::ComputeEasingCoefficient(0.05f, 0.0f), 1.0f);
	TestEqual(TEXT("A negative time constant jumps"), MeterBallistics::ComputeEasingCoefficient(0.05f, -10.0f), 1.0f);

	return true;
}

// Attack/release: a rising level eases with the attack time, a falling level with the release time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterEnvelopeAttackReleaseTest, "AudioWidgetToolkit.MeterEnvelope.AttackRelease", AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitMeterEnvelopeAttackReleaseTest::RunTest(const FString& InParameters)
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

#undef AUDIO_TOOLKIT_METER_ENVELOPE_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
