// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitEnvelopeProvider.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace AudioToolkitEnvelopeProviderTestsPrivate
{
	using namespace UE::Audio::WidgetToolkit;

	// Attack and release of 0 jump straight to each reading, so the levels are the input alone, free of the wall-clock time step.
	FAudioToolkitMeterEnvelopeSettings MakeInstantSettings()
	{
		return FAudioToolkitMeterEnvelopeSettings{
			.AttackTimeMs  = 0.0f,
			.ReleaseTimeMs = 0.0f };
	}

	// A slow release keeps a level up across back-to-back deliveries, so only a restart brings it down to 0.
	FAudioToolkitMeterEnvelopeSettings MakeSlowReleaseSettings()
	{
		return FAudioToolkitMeterEnvelopeSettings{
			.AttackTimeMs  = 0.0f,
			.ReleaseTimeMs = 10000.0f };
	}

	// Keeps the last levels delivered through SetData.
	class FChannelLevelsReceiver final : public IAudioDataReceiver<FAudioToolkitMeterChannelLevels>
	{
	public:
		virtual void SetData(const FAudioToolkitMeterChannelLevels& InData) override
		{
			LastData = InData;
			++NumDeliveries;
		}

		FAudioToolkitMeterChannelLevels LastData;
		int32 NumDeliveries = 0;
	};
}

// Per channel, each channel takes its own level, its held peak starts at that level, and a hot level is capped at full scale.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopePerChannelTest, "AudioWidgetToolkit.Envelope.PerChannelLevels", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopePerChannelTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeInstantSettings());

	const float Levels[] = { 0.2f, 0.6f, 1.5f };
	Provider.SetLevels(Levels);

	const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

	if (TestEqual(TEXT("One level per channel"), ChannelLevels.Levels.Num(), 3) && TestEqual(TEXT("One peak per channel"), ChannelLevels.Peaks.Num(), 3))
	{
		TestEqual(TEXT("First level"), ChannelLevels.Levels[0], 0.2f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Second level"), ChannelLevels.Levels[1], 0.6f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Hot level capped at full scale"), ChannelLevels.Levels[2], 1.0f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("First peak starts at its level"), ChannelLevels.Peaks[0], 0.2f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Second peak starts at its level"), ChannelLevels.Peaks[1], 0.6f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// Combined is the default mode, and its one level is the loudest channel's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeCombinedTest, "AudioWidgetToolkit.Envelope.CombinedTakesLoudest", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeCombinedTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetEnvelopeSettings(MakeInstantSettings());

	const float Levels[] = { 0.2f, 0.6f, 0.4f };
	Provider.SetLevels(Levels);

	const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

	if (TestEqual(TEXT("One level"), ChannelLevels.Levels.Num(), 1) && TestEqual(TEXT("One peak"), ChannelLevels.Peaks.Num(), 1))
	{
		TestEqual(TEXT("The level is the loudest channel's"), ChannelLevels.Levels[0], 0.6f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("The peak starts at the level"), ChannelLevels.Peaks[0], 0.6f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// A drop in level eases down with the release time rather than jumping.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeReleaseTest, "AudioWidgetToolkit.Envelope.ReleaseEases", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeReleaseTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	// The step is the wall-clock gap between deliveries, and a 50 ms gap against a 10 s release lowers the level a little.
	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeSlowReleaseSettings());

	const float Loud[] = { 0.8f };
	const float Silent[] = { 0.0f };

	Provider.SetLevels(Loud);
	FPlatformProcess::Sleep(0.05f);
	Provider.SetLevels(Silent);

	const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

	if (TestEqual(TEXT("One level"), ChannelLevels.Levels.Num(), 1))
	{
		TestTrue(TEXT("The level has started to fall"), ChannelLevels.Levels[0] < 0.8f);
		TestTrue(TEXT("The level is still releasing"), ChannelLevels.Levels[0] > 0.5f);
	}

	return true;
}

// The held peak stays at the loudest level after the level drops, until the hold time passes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopePeakHoldTest, "AudioWidgetToolkit.Envelope.PeakHoldsAfterDrop", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopePeakHoldTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	// Instant attack and release with the default 1 s hold, so the level drops at once and the peak stays.
	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeInstantSettings());

	const float Loud[] = { 0.8f };
	const float Silent[] = { 0.0f };

	Provider.SetLevels(Loud);
	Provider.SetLevels(Silent);

	const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

	if (TestEqual(TEXT("One level"), ChannelLevels.Levels.Num(), 1) && TestEqual(TEXT("One peak"), ChannelLevels.Peaks.Num(), 1))
	{
		TestEqual(TEXT("The level drops to silence"), ChannelLevels.Levels[0], 0.0f);
		TestEqual(TEXT("The peak holds the loudest level"), ChannelLevels.Peaks[0], 0.8f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// Per channel, a new channel count restarts every channel from silence; Reset drops the channels.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeChannelCountTest, "AudioWidgetToolkit.Envelope.ChannelCountChange", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeChannelCountTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeSlowReleaseSettings());

	const float LoudStereo[] = { 0.8f, 0.8f };
	const float SilentSurround[] = { 0.0f, 0.0f, 0.0f };

	Provider.SetLevels(LoudStereo);
	Provider.SetLevels(SilentSurround);

	const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

	if (TestEqual(TEXT("Levels follow the new channel count"), ChannelLevels.Levels.Num(), 3) && TestEqual(TEXT("Peaks follow the new channel count"), ChannelLevels.Peaks.Num(), 3))
	{
		for (int32 ChannelIndex = 0; ChannelIndex < 3; ++ChannelIndex)
		{
			TestEqual(FString::Printf(TEXT("Channel %d level restarts from silence"), ChannelIndex), ChannelLevels.Levels[ChannelIndex], 0.0f);
			TestEqual(FString::Printf(TEXT("Channel %d peak restarts from silence"), ChannelIndex), ChannelLevels.Peaks[ChannelIndex], 0.0f);
		}
	}

	Provider.Reset();

	TestEqual(TEXT("Reset drops the channels"), Provider.GetLatestData().Levels.Num(), 0);

	return true;
}

// Combined keeps its one level across a change of source channel count, so a stereo-to-surround switch does not drop it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeCombinedChannelCountTest, "AudioWidgetToolkit.Envelope.CombinedKeepsLevelAcrossChannelCount", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeCombinedChannelCountTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetEnvelopeSettings(MakeSlowReleaseSettings());

	const float LoudStereo[] = { 0.8f, 0.8f };
	const float SilentSurround[] = { 0.0f, 0.0f, 0.0f };

	Provider.SetLevels(LoudStereo);
	Provider.SetLevels(SilentSurround);

	const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

	if (TestEqual(TEXT("Combined keeps one level"), ChannelLevels.Levels.Num(), 1))
	{
		TestTrue(TEXT("The level releases from where it was instead of restarting"), ChannelLevels.Levels[0] > 0.5f);
	}

	return true;
}

// A mode change restarts from silence; setting the current mode again changes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeModeSwitchTest, "AudioWidgetToolkit.Envelope.ModeSwitchRestarts", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeModeSwitchTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeSlowReleaseSettings());

	const float LoudStereo[] = { 0.8f, 0.8f };
	const float SilentStereo[] = { 0.0f, 0.0f };

	Provider.SetLevels(LoudStereo);
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::Combined);

	TestEqual(TEXT("A mode change drops the channels"), Provider.GetLatestData().Levels.Num(), 0);

	Provider.SetLevels(SilentStereo);

	const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

	if (TestEqual(TEXT("Combined delivers one level after the switch"), ChannelLevels.Levels.Num(), 1))
	{
		TestEqual(TEXT("The level restarts from silence"), ChannelLevels.Levels[0], 0.0f);
	}

	Provider.SetLevels(LoudStereo);
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::Combined);

	if (TestEqual(TEXT("Setting the current mode keeps the level"), Provider.GetLatestData().Levels.Num(), 1))
	{
		TestEqual(TEXT("Setting the current mode keeps its value"), Provider.GetLatestData().Levels[0], 0.8f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// In both modes an empty input keeps the channels and reads as silence.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeEmptyInputTest, "AudioWidgetToolkit.Envelope.EmptyInputKeepsChannels", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeEmptyInputTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	const float LoudStereo[] = { 0.5f, 0.5f };

	for (const EAudioToolkitEnvelopeChannelMode ChannelMode : { EAudioToolkitEnvelopeChannelMode::Combined, EAudioToolkitEnvelopeChannelMode::PerChannel })
	{
		const bool bIsCombined = ChannelMode == EAudioToolkitEnvelopeChannelMode::Combined;
		const FString ModeName = bIsCombined ? TEXT("Combined") : TEXT("PerChannel");
		const int32 ExpectedNumChannels = bIsCombined ? 1 : 2;

		FAudioToolkitEnvelopeProvider Provider;
		Provider.SetChannelMode(ChannelMode);
		Provider.SetEnvelopeSettings(MakeInstantSettings());

		Provider.SetLevels(LoudStereo);
		Provider.SetLevels(TConstArrayView<float>());

		const FAudioToolkitMeterChannelLevels& ChannelLevels = Provider.GetLatestData();

		if (TestEqual(FString::Printf(TEXT("%s: an empty input keeps the channels"), *ModeName), ChannelLevels.Levels.Num(), ExpectedNumChannels))
		{
			for (int32 ChannelIndex = 0; ChannelIndex < ExpectedNumChannels; ++ChannelIndex)
			{
				TestEqual(FString::Printf(TEXT("%s: channel %d reads as silence"), *ModeName, ChannelIndex), ChannelLevels.Levels[ChannelIndex], 0.0f);
			}
		}
	}

	return true;
}

// A registered receiver gets the levels from the same SetLevels call.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeReceiverTest, "AudioWidgetToolkit.Envelope.DeliversToReceivers", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeReceiverTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeInstantSettings());

	const TSharedRef<FChannelLevelsReceiver> Receiver = MakeShared<FChannelLevelsReceiver>();
	Provider.AddReceiver(Receiver);

	const float Levels[] = { 0.25f, 0.5f };
	Provider.SetLevels(Levels);

	TestEqual(TEXT("One delivery"), Receiver->NumDeliveries, 1);

	if (TestEqual(TEXT("Receiver gets one level per channel"), Receiver->LastData.Levels.Num(), 2))
	{
		TestEqual(TEXT("Receiver first level"), Receiver->LastData.Levels[0], 0.25f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Receiver second level"), Receiver->LastData.Levels[1], 0.5f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// Reset delivers the cleared levels, so a receiver stops showing the last bars at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeResetDeliversTest, "AudioWidgetToolkit.Envelope.ResetDeliversClearedLevels", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeResetDeliversTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeInstantSettings());

	const TSharedRef<FChannelLevelsReceiver> Receiver = MakeShared<FChannelLevelsReceiver>();
	Provider.AddReceiver(Receiver);

	const float Levels[] = { 0.25f, 0.5f };
	Provider.SetLevels(Levels);
	Provider.Reset();

	TestEqual(TEXT("Reset delivers"), Receiver->NumDeliveries, 2);
	TestEqual(TEXT("The receiver gets no levels"), Receiver->LastData.Levels.Num(), 0);
	TestEqual(TEXT("The receiver gets no peaks"), Receiver->LastData.Peaks.Num(), 0);

	return true;
}

// A mode change delivers the cleared levels; setting the current mode again delivers nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitEnvelopeModeSwitchDeliversTest, "AudioWidgetToolkit.Envelope.ModeSwitchDeliversClearedLevels", AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS)
bool FAudioToolkitEnvelopeModeSwitchDeliversTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitEnvelopeProviderTestsPrivate;

	FAudioToolkitEnvelopeProvider Provider;
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::PerChannel);
	Provider.SetEnvelopeSettings(MakeInstantSettings());

	const TSharedRef<FChannelLevelsReceiver> Receiver = MakeShared<FChannelLevelsReceiver>();
	Provider.AddReceiver(Receiver);

	const float Levels[] = { 0.25f, 0.5f };
	Provider.SetLevels(Levels);
	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::Combined);

	TestEqual(TEXT("A mode change delivers"), Receiver->NumDeliveries, 2);
	TestEqual(TEXT("The receiver gets no levels"), Receiver->LastData.Levels.Num(), 0);

	Provider.SetChannelMode(EAudioToolkitEnvelopeChannelMode::Combined);

	TestEqual(TEXT("Setting the current mode delivers nothing"), Receiver->NumDeliveries, 2);

	return true;
}

#undef AUDIO_TOOLKIT_ENVELOPE_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
