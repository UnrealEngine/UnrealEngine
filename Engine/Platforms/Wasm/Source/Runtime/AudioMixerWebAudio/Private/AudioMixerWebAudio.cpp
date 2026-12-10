// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// The browser's audio device. The mixer's buffers go into a stereo float ring in wasm memory (8192 frames); an AudioWorklet
// on the browser's audio thread reads 128 frames per callback from the same shared memory. A feeder keeps the ring a few
// buffers ahead: a real thread, a fake thread the game thread ticks under -nothreading, or with -WebAudioThread one real
// thread that both renders the mixer and feeds the ring. Model: Linux/AudioMixerSDL.

#include "CoreMinimal.h"
#include "AudioMixer.h"
#include "AudioMixerDevice.h"
#include "AudioMixerDiagnosticState.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/SingleThreadRunnable.h"
#include "Modules/ModuleManager.h"
#include <atomic>
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <pthread.h>

DEFINE_LOG_CATEGORY_STATIC(LogAudioMixerWebAudio, Log, All);

// The page side lives in AudioMixerWebAudio.js; each call runs on the browser's main thread. Addresses go as doubles.
extern "C"
{
	/** The AudioContext and the worklet node over the ring; returns the context's sample rate, or 0 without WebAudio. */
	int AudioMixerWebAudio_Create(double RingOffset, double StateOffset, int RingFrames, int SampleRate);
	/** 1 while the device's worklet node exists (it may still read the ring), else 0. */
	int AudioMixerWebAudio_HasNode(double StateOffset);
	/** Disconnects the node and closes the context. */
	void AudioMixerWebAudio_Destroy(double StateOffset);
}

namespace Audio
{
	class FMixerPlatformWebAudio : public IAudioMixerPlatformInterface
	{
	public:
		static constexpr uint32 RingFrames = 8192; // a power of two: the counters wrap with the index
		static constexpr int32 NumChannels = 2;

		virtual ~FMixerPlatformWebAudio() override
		{
			if (bInitialized)
			{
				TeardownHardware();
			}
		}

		virtual FString GetPlatformApi() const override { return TEXT("WebAudio"); }

		virtual bool InitializeHardware() override
		{
			if (bInitialized)
			{
				return false;
			}
			if (IAudioMixer::ShouldRecycleThreads())
			{
				CreateNullDeviceThread([] {}, 1.0f, true);
			}
			// The ring and its state words live in one block that teardown frees only once the worklet has stopped
			Shared = new FShared;
			Ring = Shared->Ring;
			State = Shared->State;
			FMemory::Memzero(Shared->Ring, sizeof(Shared->Ring));
			for (std::atomic<int32>& Word : Shared->State)
			{
				Word.store(0);
			}
			struct FArgs { double Ring; double State; int32 Frames; int32 Rate; int32 Result; };
			FArgs Args{ double(UPTRINT(Ring)), StateKey(), int32(RingFrames), GetPlatformSettings().SampleRate, 0 };
			emscripten_proxy_sync(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), [](void* Arg)
			{
				FArgs* A = static_cast<FArgs*>(Arg);
				A->Result = AudioMixerWebAudio_Create(A->Ring, A->State, A->Frames, A->Rate);
			}, &Args);
			ContextSampleRate = Args.Result;
			UE_LOGF(LogAudioMixerWebAudio, Display, "WebAudio: context at %d Hz%ls", ContextSampleRate,
				ContextSampleRate ? TEXT("") : TEXT(" (none: the null device renders)"));
			bInitialized = true;
			return true;
		}

		virtual bool TeardownHardware() override
		{
			if (!bInitialized)
			{
				return true;
			}
			StopAudioStream();
			CloseAudioStream();
			ReleaseShared();
			bInitialized = false;
			return true;
		}

		/** The key of this device's record in AudioMixerWebAudio.js: its state words' address */
		double StateKey() const { return double(UPTRINT(State)); }

		/**
		 * Stops the worklet (state word 3: 2 asks, it answers 3), closes the context, then frees the ring. Without an answer
		 * in 250 ms the block is kept: a 64 KB leak is safer than a worklet reading freed memory.
		 */
		void ReleaseShared()
		{
			if (!Shared)
			{
				return;
			}
			bool bSafe = true;
			const TCHAR* How = TEXT("no context");
			if (ContextSampleRate > 0)
			{
				struct FArgs { double Key; int32 Result; };
				FArgs Args{ StateKey(), 0 };
				State[3].store(2);
				emscripten_proxy_sync(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), [](void* Arg)
				{
					FArgs* A = static_cast<FArgs*>(Arg);
					A->Result = AudioMixerWebAudio_HasNode(A->Key);
				}, &Args);
				How = TEXT("no worklet node");
				if (Args.Result)
				{
					const double Deadline = FPlatformTime::Seconds() + 0.25;
					while (State[3].load() != 3 && FPlatformTime::Seconds() < Deadline)
					{
						FPlatformProcess::SleepNoStats(0.002f);
					}
					bSafe = State[3].load() == 3;
					How = bSafe ? TEXT("worklet stopped") : TEXT("worklet did not answer");
				}
				emscripten_proxy_sync(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), [](void* Arg)
				{
					AudioMixerWebAudio_Destroy(static_cast<FArgs*>(Arg)->Key);
				}, &Args);
			}
			UE_LOGF(LogAudioMixerWebAudio, Display, "WebAudio: closed (%ls; ring %ls)", How, bSafe ? TEXT("freed") : TEXT("kept"));
			if (bSafe)
			{
				delete Shared;
			}
			Shared = nullptr;
			Ring = nullptr;
			State = nullptr;
		}

		virtual bool IsInitialized() const override { return bInitialized; }

		virtual bool GetNumOutputDevices(uint32& OutNumOutputDevices) override
		{
			OutNumOutputDevices = 1;
			return true;
		}

		virtual bool GetOutputDeviceInfo(const uint32 InDeviceIndex, FAudioPlatformDeviceInfo& OutInfo) override
		{
			OutInfo.DeviceId = TEXT("WebAudio");
			OutInfo.Name = TEXT("WebAudio");
			OutInfo.SampleRate = ContextSampleRate > 0 ? ContextSampleRate : GetPlatformSettings().SampleRate;
			OutInfo.Format = EAudioMixerStreamDataFormat::Float;
			OutInfo.NumChannels = NumChannels;
			OutInfo.OutputChannelArray = { EAudioMixerChannel::FrontLeft, EAudioMixerChannel::FrontRight };
			OutInfo.bIsSystemDefault = true;
			return true;
		}

		virtual bool GetDefaultOutputDeviceIndex(uint32& OutDefaultDeviceIndex) const override
		{
			OutDefaultDeviceIndex = AUDIO_MIXER_DEFAULT_DEVICE_INDEX;
			return true;
		}

		virtual bool OpenAudioStream(const FAudioMixerOpenStreamParams& Params) override
		{
			if (!bInitialized || AudioStreamInfo.StreamState != EAudioOutputStreamState::Closed)
			{
				return false;
			}
			OpenStreamParams = Params;
			AudioStreamInfo.Reset();
			AudioStreamInfo.OutputDeviceIndex = Params.OutputDeviceIndex;
			AudioStreamInfo.AudioMixer = Params.AudioMixer;
			AudioStreamInfo.NumOutputFrames = Params.NumFrames;
			AudioStreamInfo.NumBuffers = Params.NumBuffers;
			GetOutputDeviceInfo(0, AudioStreamInfo.DeviceInfo);
			AudioStreamInfo.DeviceInfo.SampleRate = Params.SampleRate;
			Staging.SetNumZeroed(Params.NumFrames * NumChannels);
			AudioStreamInfo.StreamState = EAudioOutputStreamState::Open;
			return true;
		}

		virtual bool CloseAudioStream() override
		{
			if (AudioStreamInfo.StreamState == EAudioOutputStreamState::Closed)
			{
				return false;
			}
			StopAudioStream();
			AudioStreamInfo.StreamState = EAudioOutputStreamState::Closed;
			return true;
		}

		virtual bool StartAudioStream() override
		{
			if (!bInitialized || (AudioStreamInfo.StreamState != EAudioOutputStreamState::Open && AudioStreamInfo.StreamState != EAudioOutputStreamState::Stopped))
			{
				return false;
			}
			BeginGeneratingAudio();
			if (ContextSampleRate > 0)
			{
				bStop.store(false);
				State[3].store(1);
				// A stream stopped while dropping starts over: not stalled until the worklet again reads nothing for half a second
				LastReadTime = 0.0;
				bDropping = false;
				if (!WantsAudioThread() || !StartAudioThread())
				{
					Feeder = FRunnableThread::Create(&FeederRunnable, TEXT("WebAudioFeeder"), 128 * 1024, TPri_AboveNormal);
				}
			}
			else
			{
				StartRunningNullDevice();
			}
			AudioStreamInfo.StreamState = EAudioOutputStreamState::Running;
			return true;
		}

		virtual bool StopAudioStream() override
		{
			if (!bInitialized || AudioStreamInfo.StreamState == EAudioOutputStreamState::Stopped || AudioStreamInfo.StreamState == EAudioOutputStreamState::Closed)
			{
				return true;
			}
			if (bAudioThreadRunning)
			{
				bStop.store(true);
				pthread_join(AudioThread, nullptr);
				bAudioThreadRunning = false;
				State[3].store(0);
				bAudioThread = false;   // the mixer's suspended fake render thread ends with StopGeneratingAudio
			}
			else if (Feeder)
			{
				bStop.store(true);
				Feeder->WaitForCompletion();
				delete Feeder;
				Feeder = nullptr;
				State[3].store(0);
			}
			else if (bIsUsingNullDevice)
			{
				StopRunningNullDevice();
			}
			if (AudioStreamInfo.StreamState == EAudioOutputStreamState::Running)
			{
				StopGeneratingAudio();
			}
			return true;
		}

		virtual FAudioPlatformDeviceInfo GetPlatformDeviceInfo() const override { return AudioStreamInfo.DeviceInfo; }

		/** ReadNextBuffer hands the mixer's next buffer here, on the feeder thread */
		virtual void SubmitBuffer(const uint8* Buffer) override
		{
			FMemory::Memcpy(Staging.GetData(), Buffer, Staging.Num() * sizeof(float));
		}

		virtual FString GetDefaultDeviceName() override { return TEXT("WebAudio"); }
		/**
		 * The project's Wasm target settings, as Wasapi and SDL read theirs. Under -nothreading the mixer shares the game thread,
		 * so SingleThreadedAudioSampleRate and SingleThreadedAudioMaxChannels, when set, replace the regular two.
		 */
		virtual FAudioPlatformSettings GetPlatformSettings() const override
		{
			const TCHAR* Section = FPlatformProperties::GetRuntimeSettingsClassName();
			FAudioPlatformSettings Settings = FAudioPlatformSettings::GetPlatformSettings(Section);
			if (!FPlatformProcess::SupportsMultithreading())
			{
				int32 Value = 0;
				if (GConfig->GetInt(Section, TEXT("SingleThreadedAudioSampleRate"), Value, GEngineIni) && Value > 0)
				{
					Settings.SampleRate = FMath::Max(Value, 8000);
				}
				if (GConfig->GetInt(Section, TEXT("SingleThreadedAudioMaxChannels"), Value, GEngineIni) && Value > 0)
				{
					Settings.MaxChannels = Value;
				}
			}
			return Settings;
		}

		virtual void ResumeContext() override {}
		virtual void SuspendContext() override {}

		/** Writes the mixer's next buffer into the ring when the ring holds TargetFill frames or fewer; false when it is full enough */
		bool FeedOneBuffer(uint32 TargetFill)
		{
			const uint32 Frames = uint32(Staging.Num() / NumChannels);
			const uint32 Read = uint32(State[0].load());
			const uint32 Write = uint32(State[1].load());
			if (!bIsDeviceInitialized)
			{
				return false;
			}
			const bool bStalled = IsWorkletStalled(Read);
			if (Write - Read > TargetFill)
			{
				return bStalled && DropOneBuffer(Frames);
			}
			ReadNextBuffer();
			State[4].store(GetDiagnosticState().GetNumOutputBufferUnderruns());
			for (uint32 Frame = 0; Frame < Frames; ++Frame)
			{
				const uint32 Index = ((Write + Frame) & (RingFrames - 1)) * NumChannels;
				Ring[Index] = Staging[Frame * NumChannels];
				Ring[Index + 1] = Staging[Frame * NumChannels + 1];
			}
			State[1].store(int32(Write + Frames));
			return true;
		}

		/** Whether the worklet has read nothing for half a second: the browser holds the context suspended (no input yet) */
		bool IsWorkletStalled(uint32 Read)
		{
			const double Now = FPlatformTime::Seconds();
			if (Read != LastRead || LastReadTime == 0.0)
			{
				if (bDropping)
				{
					bDropping = false;
					UE_LOGF(LogAudioMixerWebAudio, Log, "WebAudio: the browser plays again; the mixer's buffers go to it");
				}
				LastRead = Read;
				LastReadTime = Now;
				return false;
			}
			return (Now - LastReadTime) > 0.5;
		}

		/**
		 * While the worklet is stalled, takes and drops one mixer buffer per buffer of real time. The mixer pumps its command
		 * queue only as it renders, so with nothing taking its buffers that queue grows without bound.
		 */
		bool DropOneBuffer(uint32 Frames)
		{
			const double Now = FPlatformTime::Seconds();
			if (!bDropping)
			{
				bDropping = true;
				NextDrop = Now;
				// What the ring still holds is from before the stall: silence, not stale sound, when the browser plays again
				const uint32 Read = uint32(State[0].load());
				const uint32 Write = uint32(State[1].load());
				for (uint32 Frame = Read; Frame != Write; ++Frame)
				{
					const uint32 Index = (Frame & (RingFrames - 1)) * NumChannels;
					Ring[Index] = 0.0f;
					Ring[Index + 1] = 0.0f;
				}
				UE_LOGF(LogAudioMixerWebAudio, Log, "WebAudio: the browser plays nothing (audio suspended until the first input); the mixer runs on and its buffers are dropped");
			}
			if (Now < NextDrop)
			{
				return false;
			}
			const double BufferSeconds = double(Frames) / double(FMath::Max(AudioStreamInfo.DeviceInfo.SampleRate, 8000));
			NextDrop = FMath::Max(NextDrop + BufferSeconds, Now - 0.1);
			ReadNextBuffer();
			State[4].store(GetDiagnosticState().GetNumOutputBufferUnderruns());
			return true;
		}

		/** The ring's fill target: three mixer buffers on a feeder thread; six when the game thread feeds it, once a frame */
		uint32 TargetFill() const
		{
			const uint32 Frames = uint32(Staging.Num() / NumChannels);
			const uint32 Buffers = (FPlatformProcess::SupportsMultithreading() || bAudioThread) ? 3 : 6;
			// At least one worklet render quantum beyond a buffer, or small buffers starve the worklet; fed once a frame
			// (single-threaded), at least 125 ms so the ring outlasts a game frame
			constexpr uint32 RenderQuantum = 128;
			uint32 Floor = RenderQuantum + Frames;
			if (!FPlatformProcess::SupportsMultithreading())
			{
				Floor = FMath::Max<uint32>(Floor, uint32(FMath::Max(ContextSampleRate, 8000) / 8));
			}
			return FMath::Min<uint32>(FMath::Max<uint32>(Frames * Buffers, Floor), RingFrames - Frames);
		}

		void LogCounters(double& NextLog)
		{
			if (FPlatformTime::Seconds() >= NextLog)
			{
				NextLog = FPlatformTime::Seconds() + 10.0;
				// underruns: worklet callbacks that found the ring empty (a gap); mixer underruns: buffers the feeder took before
				// the mixer had rendered them (silence written into the ring)
				UE_LOGF(LogAudioMixerWebAudio, Display, "WebAudio: %u frames played, %u written, %d underruns, %d mixer underruns (%ls)",
					uint32(State[0].load()), uint32(State[1].load()), State[2].load(), GetDiagnosticState().GetNumOutputBufferUnderruns(), FeederName());
			}
		}

		/** The feeder thread: keeps the ring ahead of the worklet */
		uint32 Feed()
		{
			double NextLog = FPlatformTime::Seconds() + 10.0;
			while (!bStop.load())
			{
				if (!FeedOneBuffer(TargetFill()))
				{
					FPlatformProcess::SleepNoStats(0.002f);
				}
				LogCounters(NextLog);
			}
			return 0;
		}

		/** -nothreading: the fake feeder thread's tick, on the game thread once a frame; tops the ring up and returns */
		void FeedTick()
		{
			if (bStop.load())
			{
				return;
			}
			const uint32 Target = TargetFill();
			// Each buffer the ring takes is rendered here first: the ring's target can exceed the mixer's queue, and an unrendered
			// pop is silence. At most one target's worth a tick, so mixing slower than real time still hands the game thread back
			const uint32 Frames = uint32(Staging.Num() / NumChannels);
			const uint32 MaxBuffers = FMath::Max<uint32>(1, Target / FMath::Max<uint32>(Frames, 1) + 1);
			for (uint32 Fed = 0; Fed < MaxBuffers; ++Fed)
			{
				if (AudioStreamInfo.StreamState == EAudioOutputStreamState::Running && bIsDeviceInitialized)
				{
					OutputBuffer.MixNextBuffer();
				}
				if (!FeedOneBuffer(Target))
				{
					break;
				}
			}
			LogCounters(TickNextLog);
		}

		/** -nothreading with one audio thread: -WebAudioThread or bSingleThreadedAudioThread in the Wasm target settings (-NoWebAudioThread wins) */
		static bool WantsAudioThread()
		{
			if (FPlatformProcess::SupportsMultithreading() || FParse::Param(FCommandLine::Get(), TEXT("NoWebAudioThread")))
			{
				return false;
			}
			bool bSetting = false;
			GConfig->GetBool(FPlatformProperties::GetRuntimeSettingsClassName(), TEXT("bSingleThreadedAudioThread"), bSetting, GEngineIni);
			return bSetting || FParse::Param(FCommandLine::Get(), TEXT("WebAudioThread"));
		}

		/** With its own audio thread the mixer hands commands to it as to a render thread with threads (this device only) */
		virtual bool RendersOnOwnThread() const override { return bAudioThread || IAudioMixerPlatformInterface::RendersOnOwnThread(); }

		/**
		 * One real pthread renders and feeds (RenderAndFeed) in place of the fake threads -nothreading makes; the mixer hands it
		 * commands through RendersOnOwnThread. Nothing has rendered yet, so the handoff can still change. False: the game thread renders.
		 */
		bool StartAudioThread()
		{
			IConsoleVariable* Serial = IConsoleManager::Get().FindConsoleVariable(TEXT("au.DisableParallelSourceProcessing"));
			if (!Serial || !AudioRenderThread.IsValid())
			{
				UE_LOGF(LogAudioMixerWebAudio, Warning, "WebAudio: no audio thread (the mixer has no render thread); the game thread renders");
				return false;
			}
			const int32 SerialBefore = Serial->GetInt();
			Serial->Set(1, ECVF_SetByCode);
			AudioRenderThread->Suspend(true);
			bAudioThread = true;
			pthread_attr_t Attr;
			pthread_attr_init(&Attr);
			pthread_attr_setstacksize(&Attr, 1024 * 1024);   // what the mixer's render thread gets on threaded Wasm
			const int Result = pthread_create(&AudioThread, &Attr, [](void* Owner) -> void*
			{
				static_cast<FMixerPlatformWebAudio*>(Owner)->RenderAndFeed();
				return nullptr;
			}, this);
			pthread_attr_destroy(&Attr);
			if (Result != 0)
			{
				bAudioThread = false;
				AudioRenderThread->Suspend(false);
				Serial->Set(SerialBefore, ECVF_SetByCode);   // the game thread renders as without the audio thread
				UE_LOGF(LogAudioMixerWebAudio, Warning, "WebAudio: the audio thread did not start (pthread_create %d); the game thread renders", Result);
				return false;
			}
			bAudioThreadRunning = true;
			UE_LOGF(LogAudioMixerWebAudio, Display, "WebAudio: one audio thread renders and feeds (the engine runs without threads)");
			return true;
		}

		/** The audio thread: renders mixer buffers until the mixer's queue is full, as its render thread does, and keeps the ring ahead */
		uint32 RenderAndFeed()
		{
			emscripten_set_thread_name(pthread_self(), "WebAudioThread");
			FScopedFTZFloatMode FTZ;
			FMemory::SetupTLSCachesOnCurrentThread();
			double NextLog = FPlatformTime::Seconds() + 10.0;
			while (!bStop.load())
			{
				IAudioMixerPlatformInterface::Tick();
				if (!FeedOneBuffer(TargetFill()))
				{
					FPlatformProcess::SleepNoStats(0.002f);
				}
				LogCounters(NextLog);
			}
			// As the render thread does when it ends: the source manager's last commands
			OpenStreamParams.AudioMixer->OnAudioStreamShutdown();
			FMemory::ClearAndDisableTLSCachesOnCurrentThread();
			return 0;
		}

		const TCHAR* FeederName() const
		{
			return bAudioThread ? TEXT("audio thread") : FPlatformProcess::SupportsMultithreading() ? TEXT("feeder thread") : TEXT("game thread");
		}

	private:
		struct FFeederRunnable : public FRunnable, public FSingleThreadRunnable
		{
			explicit FFeederRunnable(FMixerPlatformWebAudio* InOwner) : Owner(InOwner) {}
			FMixerPlatformWebAudio* Owner;
			virtual uint32 Run() override { return Owner->Feed(); }
			// Without threads FRunnableThread::Create makes a fake thread only for a runnable with this interface
			virtual FSingleThreadRunnable* GetSingleThreadInterface() override { return this; }
			virtual void Tick() override { Owner->FeedTick(); }
		};
		FFeederRunnable FeederRunnable{ this };
		pthread_t AudioThread{};          // StartAudioThread's thread, while bAudioThreadRunning
		std::atomic<bool> bAudioThread{ false };   // this device renders and feeds on AudioThread (RendersOnOwnThread, read by the mixer on both threads)
		bool bAudioThreadRunning = false;
		double TickNextLog = 0.0;   // FeedTick's next counters line
		uint32 LastRead = 0;        // the worklet's read counter when last seen to move, and when (IsWorkletStalled)
		double LastReadTime = 0.0;
		double NextDrop = 0.0;      // DropOneBuffer's next buffer while bDropping
		bool bDropping = false;
		struct FShared
		{
			std::atomic<int32> State[5];              // frames read, frames written, underruns, running (2 stop, 3 stopped), mixer underruns
			float Ring[RingFrames * NumChannels];     // stereo frames
		};
		FShared* Shared = nullptr;    // shared with the worklet; freed by ReleaseShared only
		float* Ring = nullptr;
		std::atomic<int32>* State = nullptr;
		TArray<float> Staging;
		FRunnableThread* Feeder = nullptr;
		std::atomic<bool> bStop{ false };
		int32 ContextSampleRate = 0;
		bool bInitialized = false;
	};
}

class FAudioMixerModuleWebAudio : public IAudioDeviceModule
{
public:
	virtual bool IsAudioMixerModule() const override { return true; }

	virtual void StartupModule() override
	{
		IAudioDeviceModule::StartupModule();
		FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixerCore"));
	}

	virtual FAudioDevice* CreateAudioDevice() override { return new Audio::FMixerDevice(new Audio::FMixerPlatformWebAudio()); }
	virtual Audio::IAudioMixerPlatformInterface* CreateAudioMixerPlatformInterface() override { return new Audio::FMixerPlatformWebAudio(); }
};

IMPLEMENT_MODULE(FAudioMixerModuleWebAudio, AudioMixerWebAudio);
