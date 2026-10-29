// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "Audio.h"
#include "AudioDevice.h"
#include "AudioDeviceHandle.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "AudioMixerSubmix.h"
#include "Components/AudioComponent.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "Memory/SharedBuffer.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundSource.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedCVar.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

// A Deterministic device promises the same samples for the same input, with each sound starting on the block it was
// played in. These tests render a sound twice, each time on a fresh device pumped by hand the way Movie Render Queue
// pumps its own, and check both promises.
namespace AudioDeterministicRenderTest
{
	constexpr int32 BlocksBeforePlay = 2;
	constexpr double SecondsAfterPlay = 1.5;

	// The non-realtime renderer runs at 48 kHz, so a tone at that rate needs no sample rate conversion.
	constexpr int32 ToneSampleRate = 48000;
	constexpr int32 ToneSeconds = 2;

	struct FRender
	{
		// Interleaved, recorded from the device's main submix.
		TArray<float> Samples;
		int32 NumChannels = 0;
		int32 BlockFrames = 0;
	};

	// Returns INDEX_NONE if the render is silent.
	int32 FindFirstNonZeroFrame(const FRender& InRender)
	{
		for (int32 SampleIndex = 0; SampleIndex < InRender.Samples.Num(); ++SampleIndex)
		{
			if (InRender.Samples[SampleIndex] != 0.0f)
			{
				return SampleIndex / InRender.NumChannels;
			}
		}
		return INDEX_NONE;
	}

	void RenderBlocks(FAudioDevice& InDevice, Audio::FMixerPlatformNonRealtime& InPlatform, int32 InNumBlocks, double InBlockSeconds)
	{
		for (int32 BlockIndex = 0; BlockIndex < InNumBlocks; ++BlockIndex)
		{
			InDevice.Update(true);
			InPlatform.RenderAudio(InBlockSeconds);
		}
	}

	bool RenderOnFreshDevice(FAutomationTestBase& Test, const FString& InName, USoundBase& InSound, FRender& OutRender)
	{
		FAudioDeviceParams Params;
		Params.Scope = EAudioDeviceScope::Unique;
		Params.RenderMode = Audio::EDeviceRenderMode::Deterministic;
		FAudioDeviceHandle Device = FAudioDeviceManager::Get()->RequestAudioDevice(Params);
		if (!Test.TestTrue(FString::Printf(TEXT("%s: created a Deterministic audio device"), *InName), Device.IsValid() && Device->GetRenderMode() == Audio::EDeviceRenderMode::Deterministic))
		{
			return false;
		}

		// The non-realtime renderer is the only mixer platform that reports itself non-realtime.
		Audio::FMixerDevice* MixerDevice = static_cast<Audio::FMixerDevice*>(Device.GetAudioDevice());
		Audio::IAudioMixerPlatformInterface* Platform = MixerDevice->GetAudioMixerPlatform();
		if (!Test.TestTrue(FString::Printf(TEXT("%s: the device uses the non-realtime renderer"), *InName), Platform && Platform->IsNonRealtime()))
		{
			return false;
		}
		Audio::FMixerPlatformNonRealtime& NonRealtimePlatform = *static_cast<Audio::FMixerPlatformNonRealtime*>(Platform);

		// Otherwise every Update would also render a tick's worth of audio by itself.
		const FScopedCVar<int32> RenderEveryTick(TEXT("au.nrt.RenderEveryTick"), 0);

		const int32 BlockFrames = MixerDevice->GetNumOutputFrames();
		const double BlockSeconds = static_cast<double>(BlockFrames) / MixerDevice->GetDeviceSampleRate();
		const int32 BlocksAfterPlay = FMath::CeilToInt32(SecondsAfterPlay / BlockSeconds);

		// Update advances sounds by the app's delta time. Matching it to the rendered time keeps the editor's frame
		// rate out of the render.
		const double PreviousDeltaTime = FApp::GetDeltaTime();
		ON_SCOPE_EXIT
		{
			FApp::SetDeltaTime(PreviousDeltaTime);
		};
		FApp::SetDeltaTime(BlockSeconds);

		Audio::FMixerSubmixPtr MainSubmix = MixerDevice->GetMainSubmix().Pin();
		if (!Test.TestTrue(FString::Printf(TEXT("%s: found the device's main submix"), *InName), MainSubmix.IsValid()))
		{
			return false;
		}

		MainSubmix->OnStartRecordingOutput(static_cast<float>((BlocksBeforePlay + BlocksAfterPlay) * BlockSeconds));
		RenderBlocks(*MixerDevice, NonRealtimePlatform, BlocksBeforePlay, BlockSeconds);

		TStrongObjectPtr<UAudioComponent> Component(NewObject<UAudioComponent>());
		Component->bAutoActivate = false;
		Component->bAllowSpatialization = false;
		Component->AudioDeviceID = Device.GetDeviceID();
		Component->SetSound(&InSound);
		Component->Play();

		RenderBlocks(*MixerDevice, NonRealtimePlatform, BlocksAfterPlay, BlockSeconds);

		float RecordedNumChannels = 0.0f;
		float RecordedSampleRate = 0.0f;
		const Audio::FAlignedFloatBuffer& Recording = MainSubmix->OnStopRecordingOutput(RecordedNumChannels, RecordedSampleRate);
		OutRender.Samples = TArray<float>(Recording.GetData(), Recording.Num());
		OutRender.NumChannels = static_cast<int32>(RecordedNumChannels);
		OutRender.BlockFrames = BlockFrames;

		Component->Stop();

		const int32 ExpectedNumFrames = (BlocksBeforePlay + BlocksAfterPlay) * BlockFrames;
		const int32 RecordedNumFrames = OutRender.NumChannels > 0 ? OutRender.Samples.Num() / OutRender.NumChannels : 0;
		return Test.TestEqual(FString::Printf(TEXT("%s: recorded one block per render call"), *InName), RecordedNumFrames, ExpectedNumFrames);
	}

	void TestRendersRepeatably(FAutomationTestBase& Test, USoundBase& InSound)
	{
		constexpr int32 NumRenders = 2;
		FRender Renders[NumRenders];
		for (int32 RenderIndex = 0; RenderIndex < NumRenders; ++RenderIndex)
		{
			const FString Name = FString::Printf(TEXT("Render %d"), RenderIndex + 1);
			FRender& Render = Renders[RenderIndex];
			if (!RenderOnFreshDevice(Test, Name, InSound, Render))
			{
				return;
			}

			const int32 PlayFrame = BlocksBeforePlay * Render.BlockFrames;
			const int32 FirstNonZeroFrame = FindFirstNonZeroFrame(Render);
			Test.TestTrue(
				FString::Printf(TEXT("%s: the sound starts in the block it was played in, frames %d to %d (first non-zero frame: %d; -1 means silent)"),
					*Name, PlayFrame, PlayFrame + Render.BlockFrames - 1, FirstNonZeroFrame),
				FirstNonZeroFrame >= PlayFrame && FirstNonZeroFrame < PlayFrame + Render.BlockFrames);
		}

		const FRender& First = Renders[0];
		const FRender& Second = Renders[1];
		if (!Test.TestEqual(TEXT("Both renders have the same length"), First.Samples.Num(), Second.Samples.Num()))
		{
			return;
		}

		int32 FirstDifferentFrame = INDEX_NONE;
		for (int32 SampleIndex = 0; SampleIndex < First.Samples.Num(); ++SampleIndex)
		{
			if (FMemory::Memcmp(&First.Samples[SampleIndex], &Second.Samples[SampleIndex], sizeof(float)) != 0)
			{
				FirstDifferentFrame = SampleIndex / First.NumChannels;
				break;
			}
		}
		Test.TestEqual(TEXT("The renders are bit-identical (first differing frame; -1 means none)"), FirstDifferentFrame, INDEX_NONE);
	}

	// Not one-shot, so it plays for the whole render.
	UMetaSoundSource* CreateSineMetaSound(FAutomationTestBase& Test)
	{
		FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
		FMetaSoundBuilderNodeInputHandle OnFinishedInput;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOutNodeInputs;
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		constexpr bool bIsOneShot = false;
		UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
			"Deterministic Render Test",
			OnPlayOutput,
			OnFinishedInput,
			AudioOutNodeInputs,
			Result,
			EMetaSoundOutputAudioFormat::Mono,
			bIsOneShot);
		if (!Builder)
		{
			Test.AddError(TEXT("Failed to create a MetaSound source builder"));
			return nullptr;
		}

		if (!Test.TestTrue(TEXT("Created a mono MetaSound source builder"), Result == EMetaSoundBuilderResult::Succeeded && AudioOutNodeInputs.Num() == 1))
		{
			return nullptr;
		}

		const FMetaSoundNodeHandle Oscillator = Builder->AddNodeByClassName({ "UE", "Sine", "Audio" }, Result);
		if (!Test.TestTrue(TEXT("Added a sine oscillator"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		const FMetaSoundBuilderNodeOutputHandle OscillatorAudio = Builder->FindNodeOutputByName(Oscillator, "Audio", Result);
		if (!Test.TestTrue(TEXT("Found the oscillator's audio output"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		Builder->ConnectNodes(OscillatorAudio, AudioOutNodeInputs[0], Result);
		if (!Test.TestTrue(TEXT("Connected the oscillator to the MetaSound's output"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		return Cast<UMetaSoundSource>(Builder->BuildNewMetaSound("DeterministicRenderTestSine").GetObject());
	}

	// A cosine, so the first sample is already non-zero.
	USoundWave* CreateToneWave(ESoundWaveLoadingBehavior InLoadingBehavior)
	{
		constexpr int32 NumFrames = ToneSampleRate * ToneSeconds;
		TArray<int16> Samples;
		Samples.SetNumUninitialized(NumFrames);
		for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
		{
			Samples[FrameIndex] = static_cast<int16>(8192.0f * FMath::Cos(UE_TWO_PI * 440.0f * static_cast<float>(FrameIndex) / ToneSampleRate));
		}

		TArray<uint8> WaveFile;
		SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num() * static_cast<int32>(sizeof(int16)), 1, ToneSampleRate);

		USoundWave* Wave = NewObject<USoundWave>();
		Wave->LoadingBehavior = InLoadingBehavior;
		Wave->RawData.UpdatePayload(FSharedBuffer::Clone(WaveFile.GetData(), WaveFile.Num()));
		Wave->SetImportedSampleRate(ToneSampleRate);
		Wave->SetSampleRate(ToneSampleRate);
		Wave->NumChannels = 1;
		Wave->TotalSamples = NumFrames;
		Wave->Duration = ToneSeconds;
		Wave->InvalidateCompressedData();

		// Leaves the wave as a loaded asset would be: platform data built, nothing of it in the stream cache yet.
		Wave->CachePlatformData();

		return Wave;
	}

	bool IsAudioEnabled(FAutomationTestBase& Test)
	{
		if (!FAudioDeviceManager::Get())
		{
			Test.AddWarning(TEXT("Audio is disabled in this process; skipping."));
			return false;
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioDeterministicRenderMetaSoundSourceTest,
	"Audio.Mixer.DeterministicRender.MetaSoundSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioDeterministicRenderMetaSoundSourceTest::RunTest(const FString& Parameters)
{
	using namespace AudioDeterministicRenderTest;

	if (!IsAudioEnabled(*this))
	{
		return true;
	}

	TStrongObjectPtr<UMetaSoundSource> MetaSound(CreateSineMetaSound(*this));
	if (!TestNotNull(TEXT("Built a MetaSound source"), MetaSound.Get()))
	{
		return false;
	}

	TestRendersRepeatably(*this, *MetaSound);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioDeterministicRenderSoundWaveTest,
	"Audio.Mixer.DeterministicRender.SoundWave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioDeterministicRenderSoundWaveTest::RunTest(const FString& Parameters)
{
	using namespace AudioDeterministicRenderTest;

	if (!IsAudioEnabled(*this))
	{
		return true;
	}

	TStrongObjectPtr<USoundWave> Wave(CreateToneWave(ESoundWaveLoadingBehavior::ForceInline));
	TestRendersRepeatably(*this, *Wave);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioDeterministicRenderStreamedSoundWaveTest,
	"Audio.Mixer.DeterministicRender.StreamedSoundWave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioDeterministicRenderStreamedSoundWaveTest::RunTest(const FString& Parameters)
{
	using namespace AudioDeterministicRenderTest;

	if (!IsAudioEnabled(*this))
	{
		return true;
	}

	TStrongObjectPtr<USoundWave> Wave(CreateToneWave(ESoundWaveLoadingBehavior::LoadOnDemand));
	if (!TestTrue(TEXT("The wave streams (au.editor.ForceAudioNonStreaming=1 prevents it)"), Wave->IsStreaming()))
	{
		return false;
	}

	TestRendersRepeatably(*this, *Wave);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
