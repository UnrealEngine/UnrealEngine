// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"

BEGIN_DEFINE_SPEC(
	FSubmixRecordingSpec,
	TEXT("Audio.Mixer.SubmixRecording"),
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FSubmixRecordingSpec)

void FSubmixRecordingSpec::Define()
{
	// With nothing playing, the main submix auto-disables. It used to skip recording while disabled, so a recording
	// came out shorter than the time it covered, or empty.
	LatentIt(TEXT("records silence for as long as it ran"), FTimespan::FromSeconds(10.0), [this](const FDoneDelegate& Done)
	{
		FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		Audio::FMixerDevice* MixerDevice = DeviceManager ? static_cast<Audio::FMixerDevice*>(DeviceManager->GetMainAudioDeviceHandle().GetAudioDevice()) : nullptr;
		if (!TestNotNull(TEXT("Main audio device"), MixerDevice))
		{
			Done.Execute();
			return;
		}

		constexpr double RecordSeconds = 2.0;
		MixerDevice->StartRecording(nullptr, RecordSeconds);
		const double StartTime = FPlatformTime::Seconds();

		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, MixerDevice, StartTime, Done](float)
		{
			const double ElapsedSeconds = FPlatformTime::Seconds() - StartTime;
			float NumChannels = 0.0f;
			float SampleRate = 0.0f;
			const Audio::FAlignedFloatBuffer& Recorded = MixerDevice->StopRecording(nullptr, NumChannels, SampleRate);

			const double RecordedSeconds = (NumChannels > 0.0f && SampleRate > 0.0f) ? Recorded.Num() / (NumChannels * SampleRate) : 0.0;

			// The start is queued on the audio thread and the device renders in blocks, so allow some slack.
			TestTrue(FString::Printf(TEXT("Recorded %.3f s of %.3f s"), RecordedSeconds, ElapsedSeconds), RecordedSeconds >= 0.8 * ElapsedSeconds);
			Done.Execute();
			return false;
		}), RecordSeconds);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
