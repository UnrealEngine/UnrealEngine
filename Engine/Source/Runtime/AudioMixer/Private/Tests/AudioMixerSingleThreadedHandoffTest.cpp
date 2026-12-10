// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AudioDeviceHandle.h"
#include "AudioDeviceManager.h"
#include "AudioMixer.h"
#include "AudioMixerDevice.h"
#include "AudioThread.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IAudioMixerGeneratorSource.h"
#include "Sound/SoundGenerator.h"

#include <atomic>

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Audio::SingleThreadedHandoffTest
{
	/** Mono silence that never finishes, counting what it renders. */
	class FTestGenerator final : public ISoundGenerator
	{
	public:
		virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
		{
			FMemory::Memzero(OutAudio, NumSamples * sizeof(float));
			SamplesGenerated.fetch_add(NumSamples, std::memory_order_relaxed);
			return NumSamples;
		}

		virtual int32 GetNumChannels() const override
		{
			return 1;
		}

		std::atomic<int64> SamplesGenerated{0};
	};

	/**
	 * A platform with no hardware and no render thread: it says it does not render on its own thread, as a single-threaded
	 * platform does, and renders only when the test steps it, on the audio thread that updates the mixer.
	 */
	class FSteppedPlatform final : public IAudioMixerPlatformInterface
	{
	public:
		virtual FString GetPlatformApi() const override { return TEXT("SteppedTest"); }
		virtual bool InitializeHardware() override { bInitialized = true; return true; }
		virtual bool TeardownHardware() override { StopAudioStream(); CloseAudioStream(); bInitialized = false; return true; }
		virtual bool IsInitialized() const override { return bInitialized; }
		virtual bool RendersOnOwnThread() const override { return false; }

		virtual bool GetOutputDeviceInfo(const uint32 InDeviceIndex, FAudioPlatformDeviceInfo& OutInfo) override
		{
			OutInfo = MakeDeviceInfo(GetPlatformSettings().SampleRate);
			return true;
		}

		virtual bool OpenAudioStream(const FAudioMixerOpenStreamParams& Params) override
		{
			OpenStreamParams = Params;
			AudioStreamInfo.Reset();
			AudioStreamInfo.DeviceInfo = MakeDeviceInfo(Params.SampleRate);
			AudioStreamInfo.AudioMixer = Params.AudioMixer;
			AudioStreamInfo.NumBuffers = Params.NumBuffers;
			AudioStreamInfo.NumOutputFrames = Params.NumFrames;
			AudioStreamInfo.StreamState = EAudioOutputStreamState::Open;
			return true;
		}

		virtual bool CloseAudioStream() override
		{
			AudioStreamInfo.StreamState = EAudioOutputStreamState::Closed;
			return true;
		}

		/** Sets up the output buffers like BeginGeneratingAudio, without its render thread. */
		virtual bool StartAudioStream() override
		{
			const int32 NumSamples = OpenStreamParams.NumFrames * AudioStreamInfo.DeviceInfo.NumChannels;
			OutputBuffer.Init(AudioStreamInfo.AudioMixer, NumSamples, FMath::Max(OpenStreamParams.NumBuffers, 2), AudioStreamInfo.DeviceInfo.Format);
			AudioStreamInfo.StreamState = EAudioOutputStreamState::Running;
			return true;
		}

		virtual bool StopAudioStream() override
		{
			if (AudioStreamInfo.StreamState == EAudioOutputStreamState::Running)
			{
				AudioStreamInfo.StreamState = EAudioOutputStreamState::Stopped;
			}
			return true;
		}

		virtual FAudioPlatformDeviceInfo GetPlatformDeviceInfo() const override { return AudioStreamInfo.DeviceInfo; }
		virtual FString GetDefaultDeviceName() override { return TEXT("Stepped Test Device"); }
		virtual FAudioPlatformSettings GetPlatformSettings() const override
		{
			return FAudioPlatformSettings::GetPlatformSettings(FPlatformProperties::GetRuntimeSettingsClassName());
		}

		/** Consumes one rendered buffer, as hardware would, then renders until the queue is full again. */
		void Step()
		{
			int32 BytesPopped = 0;
			OutputBuffer.PopBufferData(BytesPopped);
			Tick();
		}

	private:
		static FAudioPlatformDeviceInfo MakeDeviceInfo(int32 InSampleRate)
		{
			FAudioPlatformDeviceInfo Info;
			Info.Name = TEXT("Stepped Test Device");
			Info.DeviceId = Info.Name;
			Info.SampleRate = InSampleRate;
			Info.NumChannels = 2;
			Info.OutputChannelArray = { EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight };
			Info.Format = EAudioMixerStreamDataFormat::Float;
			Info.bIsSystemDefault = true;
			return Info;
		}

		bool bInitialized = false;
	};

	/** Makes mixer devices on FSteppedPlatform; the test passes it to RequestAudioDevice. */
	class FSteppedDeviceModule final : public IAudioDeviceModule
	{
	public:
		virtual bool IsAudioMixerModule() const override { return true; }
		virtual FAudioDevice* CreateAudioDevice() override
		{
			Platform = new FSteppedPlatform();
			return new FMixerDevice(Platform);
		}

		FSteppedPlatform* Platform = nullptr;
	};
}

// A platform that does not render on its own thread (RendersOnOwnThread false) gets the single-threaded command handoff:
// render and Update run on one thread, and what Update queued runs at the render after the next Update. A source played on
// such a device must start rendering within a few Update and render steps (before the handoff was fixed it never started).
// The stepped platform runs that path in a normal, multithreaded automation run, with or without an audio thread.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMixerSingleThreadedHandoffTest,
	"System.Engine.Audio.AudioMixer.SingleThreadedCommandHandoff",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAudioMixerSingleThreadedHandoffTest::RunTest(const FString& Parameters)
{
	using namespace Audio::SingleThreadedHandoffTest;

	FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
	if (!DeviceManager)
	{
		AddInfo(TEXT("Skipped: no audio device manager (-nosound)."));
		return true;
	}
	struct FState
	{
		// Single-threaded mixing has one thread create, update and render the device, as under -nothreading. With the audio
		// thread suspended, audio commands run in place on the game thread, so the test holds it suspended throughout.
		// First member, so it resumes last, after the device is torn down.
		TOptional<FAudioThreadSuspendContext> SuspendAudioThread;
		FSteppedDeviceModule Module;
		FAudioDeviceHandle Device;
		TSharedPtr<FTestGenerator, ESPMode::ThreadSafe> Generator;
		TUniquePtr<Audio::IAudioMixerGeneratorSource> Source;
		int32 StepsLeft = 0;
		double Deadline = 0.0;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	State->SuspendAudioThread.Emplace();

	// The device reads au.NumGeneratorSources (0 by default) when it initializes: give this one a slot, then restore it.
	// Both sets keep the cvar's current priority, so later config can still change it.
	IConsoleVariable* NumGeneratorSources = IConsoleManager::Get().FindConsoleVariable(TEXT("au.NumGeneratorSources"));
	const int32 PreviousNumGeneratorSources = NumGeneratorSources ? NumGeneratorSources->GetInt() : 0;
	const bool bRaiseNumGeneratorSources = NumGeneratorSources && PreviousNumGeneratorSources < 1;
	if (bRaiseNumGeneratorSources)
	{
		NumGeneratorSources->SetWithCurrentPriority(1);
	}

	FAudioDeviceParams Params;
	Params.Scope = EAudioDeviceScope::Unique;
	Params.AudioModule = &State->Module;
	State->Device = DeviceManager->RequestAudioDevice(Params);

	if (bRaiseNumGeneratorSources)
	{
		NumGeneratorSources->SetWithCurrentPriority(PreviousNumGeneratorSources);
	}
	Audio::FMixerDevice* Mixer = State->Device.IsValid() ? static_cast<Audio::FMixerDevice*>(State->Device.GetAudioDevice()) : nullptr;
	if (!TestTrue(TEXT("The stepped test device is created"), Mixer != nullptr && State->Module.Platform != nullptr))
	{
		return true;
	}

	State->Generator = MakeShared<FTestGenerator, ESPMode::ThreadSafe>();
	State->Source = Mixer->CreateGeneratorSource(State->Generator.ToSharedRef());
	if (!State->Source.IsValid() || State->Source->IsDone())
	{
		AddInfo(TEXT("Skipped: the test device has no free generator source (au.NumGeneratorSources)."));
		State->Source.Reset();
		return true;
	}
	State->Source->Play();

	// Each engine tick updates the device on the audio thread; one step per tick renders there too, after that Update.
	State->StepsLeft = 8;
	State->Deadline = FPlatformTime::Seconds() + 10.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		if (State->Generator->SamplesGenerated.load() == 0 && State->StepsLeft > 0 && FPlatformTime::Seconds() < State->Deadline)
		{
			--State->StepsLeft;
			FSteppedPlatform* Platform = State->Module.Platform;
			FAudioThread::RunCommandOnAudioThread([Platform]() { Platform->Step(); });
			return false;
		}

		// No queued step may run once the device is gone
		FAudioCommandFence Fence;
		Fence.BeginFence();
		Fence.Wait();

		TestTrue(TEXT("The source renders within a few Update and render steps"), State->Generator->SamplesGenerated.load() > 0);
		State->Source->Stop();
		State->Source.Reset();
		return true;
	}));
	return true;
}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
