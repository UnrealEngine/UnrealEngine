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
#include "AudioStreamingCache.h"
#include "Components/AudioComponent.h"
#include "ContentStreaming.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "Memory/SharedBuffer.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundEngineNodesNames.h"
#include "MetasoundSource.h"
#include "Misc/App.h"
#include "Misc/IQueuedWork.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedCVar.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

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

	// Uncompressed, so the default 256 KB stream chunks split it into several, and a play from LongToneStartSeconds
	// seeks to a chunk that nothing has requested yet.
	constexpr int32 LongToneSeconds = 12;
	constexpr float LongToneStartSeconds = 10.0f;
	constexpr uint32 LongToneMinNumChunks = 4;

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

	bool RenderOnFreshDevice(FAutomationTestBase& Test, const FString& InName, USoundBase& InSound, float InStartSeconds, FRender& OutRender)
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
		Component->Play(InStartSeconds);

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

	void TestRendersRepeatably(FAutomationTestBase& Test, USoundBase& InSound, float InStartSeconds = 0.0f)
	{
		constexpr int32 NumRenders = 2;
		FRender Renders[NumRenders];
		for (int32 RenderIndex = 0; RenderIndex < NumRenders; ++RenderIndex)
		{
			const FString Name = FString::Printf(TEXT("Render %d"), RenderIndex + 1);
			FRender& Render = Renders[RenderIndex];
			if (!RenderOnFreshDevice(Test, Name, InSound, InStartSeconds, Render))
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

	struct FMonoSourceBuilder
	{
		UMetaSoundSourceBuilder* Builder = nullptr;
		FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
		FMetaSoundBuilderNodeInputHandle AudioOutInput;
	};

	// Not one-shot, so the MetaSound plays for the whole render.
	bool CreateMonoSourceBuilder(FAutomationTestBase& Test, FName InBuilderName, FMonoSourceBuilder& OutSource)
	{
		FMetaSoundBuilderNodeInputHandle OnFinishedInput;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOutNodeInputs;
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		constexpr bool bIsOneShot = false;
		OutSource.Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
			InBuilderName,
			OutSource.OnPlayOutput,
			OnFinishedInput,
			AudioOutNodeInputs,
			Result,
			EMetaSoundOutputAudioFormat::Mono,
			bIsOneShot);
		if (!OutSource.Builder)
		{
			Test.AddError(TEXT("Failed to create a MetaSound source builder"));
			return false;
		}

		if (!Test.TestTrue(TEXT("Created a mono MetaSound source builder"), Result == EMetaSoundBuilderResult::Succeeded && AudioOutNodeInputs.Num() == 1))
		{
			return false;
		}

		OutSource.AudioOutInput = AudioOutNodeInputs[0];
		return true;
	}

	UMetaSoundSource* CreateSineMetaSound(FAutomationTestBase& Test)
	{
		FMonoSourceBuilder Source;
		if (!CreateMonoSourceBuilder(Test, "Deterministic Render Test", Source))
		{
			return nullptr;
		}
		UMetaSoundSourceBuilder* Builder = Source.Builder;
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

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

		Builder->ConnectNodes(OscillatorAudio, Source.AudioOutInput, Result);
		if (!Test.TestTrue(TEXT("Connected the oscillator to the MetaSound's output"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		return Cast<UMetaSoundSource>(Builder->BuildNewMetaSound("DeterministicRenderTestSine").GetObject());
	}

	// A wave player decodes inside the MetaSound's own render, not in the source's decode task.
	UMetaSoundSource* CreateWavePlayerMetaSound(FAutomationTestBase& Test, USoundWave& InWave, float InStartSeconds)
	{
		FMonoSourceBuilder Source;
		if (!CreateMonoSourceBuilder(Test, "Deterministic Render Test Wave Player", Source))
		{
			return nullptr;
		}
		UMetaSoundSourceBuilder* Builder = Source.Builder;
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

		const FMetaSoundNodeHandle Player = Builder->AddNodeByClassName({ Metasound::EngineNodes::Namespace, "Wave Player", Metasound::EngineNodes::MonoVariant }, Result);
		if (!Test.TestTrue(TEXT("Added a mono wave player"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		Builder->SetNodeInputDefault(Player, "Wave Asset", static_cast<UObject*>(&InWave), Result);
		if (!Test.TestTrue(TEXT("Set the wave player's wave"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		Builder->SetNodeInputDefault(Player, "Start Time", InStartSeconds, Result);
		if (!Test.TestTrue(TEXT("Set the wave player's start time"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		const FMetaSoundBuilderNodeInputHandle PlayInput = Builder->FindNodeInputByName(Player, "Play", Result);
		if (!Test.TestTrue(TEXT("Found the wave player's play input"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		Builder->ConnectNodes(Source.OnPlayOutput, PlayInput, Result);
		if (!Test.TestTrue(TEXT("Connected the MetaSound's On Play to the wave player"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		const FMetaSoundBuilderNodeOutputHandle PlayerAudio = Builder->FindNodeOutputByName(Player, "Out Mono", Result);
		if (!Test.TestTrue(TEXT("Found the wave player's audio output"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		Builder->ConnectNodes(PlayerAudio, Source.AudioOutInput, Result);
		if (!Test.TestTrue(TEXT("Connected the wave player to the MetaSound's output"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		return Cast<UMetaSoundSource>(Builder->BuildNewMetaSound("DeterministicRenderTestWavePlayer").GetObject());
	}

	// A cosine, so the first sample is already non-zero.
	USoundWave* CreateToneWave(ESoundWaveLoadingBehavior InLoadingBehavior, int32 InSeconds = ToneSeconds, bool bInUncompressed = false)
	{
		const int32 NumFrames = ToneSampleRate * InSeconds;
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
		Wave->Duration = InSeconds;
		if (bInUncompressed)
		{
			Wave->SetSoundAssetCompressionType(ESoundAssetCompressionType::PCM);
		}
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

	constexpr uint32 BlockerTimeoutMs = 10000;
	constexpr double BlockerStartTimeoutSeconds = 2.0;

	// Holds a thread pool worker until released. It gives up after BlockerTimeoutMs, so a wait that needs a free
	// worker fails the test instead of hanging it.
	class FThreadPoolWorkerBlocker final : public IQueuedWork
	{
	public:
		FThreadPoolWorkerBlocker(FEvent& InRelease, std::atomic<int32>& InNumStarted, std::atomic<int32>& InNumGaveUp)
			: Release(InRelease)
			, NumStarted(InNumStarted)
			, NumGaveUp(InNumGaveUp)
		{
		}

		virtual void DoThreadedWork() override
		{
			++NumStarted;
			if (!Release.Wait(BlockerTimeoutMs))
			{
				++NumGaveUp;
			}
			Finished->Trigger();
		}

		virtual void Abandon() override
		{
			Finished->Trigger();
		}

		void WaitUntilFinished()
		{
			Finished->Wait();
		}

	private:
		FEvent& Release;
		std::atomic<int32>& NumStarted;
		std::atomic<int32>& NumGaveUp;
		FEventRef Finished{ EEventMode::ManualReset };
	};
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioDeterministicRenderStreamedSoundWaveFromStartTimeTest,
	"Audio.Mixer.DeterministicRender.StreamedSoundWaveFromStartTime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioDeterministicRenderStreamedSoundWaveFromStartTimeTest::RunTest(const FString& Parameters)
{
	using namespace AudioDeterministicRenderTest;

	if (!IsAudioEnabled(*this))
	{
		return true;
	}

	constexpr bool bUncompressed = true;
	TStrongObjectPtr<USoundWave> Wave(CreateToneWave(ESoundWaveLoadingBehavior::LoadOnDemand, LongToneSeconds, bUncompressed));
	if (!TestTrue(TEXT("The wave streams (au.editor.ForceAudioNonStreaming=1 prevents it)"), Wave->IsStreaming()))
	{
		return false;
	}
	if (!TestTrue(TEXT("The wave can seek while streaming"), Wave->IsSeekable()))
	{
		return false;
	}
	if (!TestTrue(FString::Printf(TEXT("The wave has at least %u chunks (it has %u)"), LongToneMinNumChunks, Wave->GetNumChunks()), Wave->GetNumChunks() >= LongToneMinNumChunks))
	{
		return false;
	}

	TestRendersRepeatably(*this, *Wave, LongToneStartSeconds);
	return true;
}

// Played from the start, the wave's first chunk is already resident by the time the wave player asks for it, so only a
// seek reliably misses the cache here.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioDeterministicRenderMetaSoundWavePlayerFromStartTimeTest,
	"Audio.Mixer.DeterministicRender.MetaSoundWavePlayerFromStartTime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioDeterministicRenderMetaSoundWavePlayerFromStartTimeTest::RunTest(const FString& Parameters)
{
	using namespace AudioDeterministicRenderTest;

	if (!IsAudioEnabled(*this))
	{
		return true;
	}

	constexpr bool bUncompressed = true;
	TStrongObjectPtr<USoundWave> Wave(CreateToneWave(ESoundWaveLoadingBehavior::LoadOnDemand, LongToneSeconds, bUncompressed));
	if (!TestTrue(TEXT("The wave streams (au.editor.ForceAudioNonStreaming=1 prevents it)"), Wave->IsStreaming()))
	{
		return false;
	}
	if (!TestTrue(FString::Printf(TEXT("The wave has at least %u chunks (it has %u)"), LongToneMinNumChunks, Wave->GetNumChunks()), Wave->GetNumChunks() >= LongToneMinNumChunks))
	{
		return false;
	}

	TStrongObjectPtr<UMetaSoundSource> MetaSound(CreateWavePlayerMetaSound(*this, *Wave, LongToneStartSeconds));
	if (!TestNotNull(TEXT("Built a wave player MetaSound source"), MetaSound.Get()))
	{
		return false;
	}

	TestRendersRepeatably(*this, *MetaSound);
	return true;
}

// A Deterministic device's chunk wait holds the stream cache's lock, so it mustn't need a free GThreadPool worker to
// run the chunk's DDC read: the workers could all be blocked on that same lock.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioDeterministicRenderChunkLoadWithBusyThreadPoolTest,
	"Audio.Mixer.DeterministicRender.ChunkLoadWithBusyThreadPool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioDeterministicRenderChunkLoadWithBusyThreadPoolTest::RunTest(const FString& Parameters)
{
	using namespace AudioDeterministicRenderTest;

	if (!IsAudioEnabled(*this))
	{
		return true;
	}

	constexpr bool bUncompressed = true;
	TStrongObjectPtr<USoundWave> Wave(CreateToneWave(ESoundWaveLoadingBehavior::LoadOnDemand, LongToneSeconds, bUncompressed));
	if (!TestTrue(TEXT("The wave streams (au.editor.ForceAudioNonStreaming=1 prevents it)"), Wave->IsStreaming()))
	{
		return false;
	}
	if (!TestTrue(FString::Printf(TEXT("The wave has at least %u chunks (it has %u)"), LongToneMinNumChunks, Wave->GetNumChunks()), Wave->GetNumChunks() >= LongToneMinNumChunks))
	{
		return false;
	}

	// The last chunk, so the request doesn't also queue a look-ahead load of the next one.
	const uint32 ChunkIndex = Wave->GetNumChunks() - 1;
	const TSharedRef<const FSoundWaveData> WaveData = Wave->GetSoundWaveProxy()->GetSoundWaveDataRef();

	FEventRef ReleaseBlockers(EEventMode::ManualReset);
	std::atomic<int32> NumBlockersStarted = 0;
	std::atomic<int32> NumBlockersGaveUp = 0;
	const int32 NumWorkers = GThreadPool->GetNumThreads();
	TArray<TUniquePtr<FThreadPoolWorkerBlocker>> Blockers;
	for (int32 WorkerIndex = 0; WorkerIndex < NumWorkers; ++WorkerIndex)
	{
		Blockers.Add(MakeUnique<FThreadPoolWorkerBlocker>(*ReleaseBlockers.Get(), NumBlockersStarted, NumBlockersGaveUp));
		GThreadPool->AddQueuedWork(Blockers.Last().Get());
	}
	ON_SCOPE_EXIT
	{
		ReleaseBlockers->Trigger();
		for (const TUniquePtr<FThreadPoolWorkerBlocker>& Blocker : Blockers)
		{
			if (!GThreadPool->RetractQueuedWork(Blocker.Get()))
			{
				Blocker->WaitUntilFinished();
			}
		}
	};

	const double StartDeadline = FPlatformTime::Seconds() + BlockerStartTimeoutSeconds;
	while (NumBlockersStarted.load() < NumWorkers && FPlatformTime::Seconds() < StartDeadline)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	if (NumBlockersStarted.load() < NumWorkers)
	{
		AddWarning(FString::Printf(TEXT("Only %d of %d GThreadPool workers could be occupied (other work is running); skipping."), NumBlockersStarted.load(), NumWorkers));
		return true;
	}

	FAudioChunkHandle Chunk;
	{
		Audio::FScopedBlockForChunkLoads BlockForChunkLoads(true);
		constexpr bool bBlockForLoad = true;
		constexpr bool bForImmediatePlayback = true;
		Chunk = IStreamingManager::Get().GetAudioStreamingManager().GetLoadedChunk(WaveData, ChunkIndex, bBlockForLoad, bForImmediatePlayback);
	}

	TestEqual(TEXT("The chunk loaded before any GThreadPool worker was free (workers that gave up waiting first)"), NumBlockersGaveUp.load(), 0);
	TestTrue(FString::Printf(TEXT("A scoped request returned chunk %u"), ChunkIndex), Chunk.IsValid() && Chunk.Num() > 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
