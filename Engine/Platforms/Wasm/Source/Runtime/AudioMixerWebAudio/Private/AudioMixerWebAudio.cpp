// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.5): the browser's audio device. The mixer's buffers go into a ring in wasm memory (float
// stereo, 8192 frames); an AudioWorklet on the browser's audio thread reads 128 frames per callback from the same shared
// memory. A feeder thread keeps the ring a few buffers ahead of the worklet. Counters in the ring's state words (frames read,
// frames written, underruns) are shared with the worklet and logged every ten seconds. Model: Linux/AudioMixerSDL.

#include "CoreMinimal.h"
#include "AudioMixer.h"
#include "AudioMixerDevice.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HAL/PlatformProcess.h"
#include "Modules/ModuleManager.h"
#include <atomic>
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>

DEFINE_LOG_CATEGORY_STATIC(LogAudioMixerWebAudio, Log, All);

/**
 * Main thread: an AudioContext, the worklet (from a Blob URL, so the page stages no extra file) and its node over the
 * shared ring. Returns the context's sample rate, or 0 without WebAudio. The context starts on the first pointer or key
 * press where the browser's autoplay policy holds it suspended.
 */
EM_JS(int, AudioMixerWebAudio_Create, (double RingOffset, double StateOffset, int RingFrames, int SampleRate), {
	if (typeof AudioContext === "undefined" || typeof AudioWorkletNode === "undefined") {
		console.log("WebAudio: not available");
		return 0;
	}
	var Context;
	try {
		Context = new AudioContext({ sampleRate: SampleRate, latencyHint: "interactive" });
	} catch (Error) {
		console.log("WebAudio: no AudioContext: " + Error);
		return 0;
	}
	Module["ueAudioContext"] = Context;
	// UE59 W68: one record per device, keyed by its state words' address, for AudioMixerWebAudio_Destroy
	var Device = { Context: Context, Node: null, Resume: null, Closed: false };
	(Module["ueAudioDevices"] = Module["ueAudioDevices"] || {})[StateOffset] = Device;
	var Source = [
		"class UEFeed extends AudioWorkletProcessor {",
		"  constructor(Options) {",
		"    super();",
		"    var O = Options.processorOptions;",
		"    this.Ring = new Float32Array(O.Buffer, O.Ring, O.Frames * 2);",
		"    this.State = new Int32Array(O.Buffer, O.State, 4);",
		"    this.Mask = O.Frames - 1;",
		"  }",
		"  process(Inputs, Outputs) {",
		"    var Out = Outputs[0], L = Out[0], R = Out.length > 1 ? Out[1] : null, N = L.length;",
		// UE59 W68: state word 3 = 2 asks the worklet to stop before the ring is freed: it answers 3 and returns false, so the
		// browser calls it no more and it never reads the freed memory
		"    if (Atomics.load(this.State, 3) >= 2) {",
		"      Atomics.store(this.State, 3, 3); L.fill(0); if (R) { R.fill(0); }",
		"      return false;",
		"    }",
		"    var Read = Atomics.load(this.State, 0) >>> 0, Write = Atomics.load(this.State, 1) >>> 0;",
		"    if (((Write - Read) >>> 0) < N) {",
		"      L.fill(0); if (R) { R.fill(0); }",
		"      if (Atomics.load(this.State, 3) !== 0) { Atomics.add(this.State, 2, 1); }",
		"      return true;",
		"    }",
		"    for (var I = 0; I < N; ++I) {",
		"      var K = ((Read + I) & this.Mask) * 2;",
		"      L[I] = this.Ring[K]; if (R) { R[I] = this.Ring[K + 1]; }",
		"    }",
		"    Atomics.store(this.State, 0, (Read + N) | 0);",
		"    return true;",
		"  }",
		"}",
		"registerProcessor('ue-feed', UEFeed);"
	].join("\n");
	var Url = URL.createObjectURL(new Blob([Source], { type: "application/javascript" }));
	Context.audioWorklet.addModule(Url).then(function() {
		if (Device.Closed) {
			return;   // UE59 W68: torn down before the module loaded: no node over the freed ring
		}
		var Node = new AudioWorkletNode(Context, "ue-feed", {
			numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2],
			processorOptions: { Buffer: HEAPF32.buffer, Ring: RingOffset, State: StateOffset, Frames: RingFrames } });
		Node.connect(Context.destination);
		Module["ueAudioNode"] = Node;
		Device.Node = Node;
		console.log("WebAudio: worklet running at " + Context.sampleRate + " Hz, context " + Context.state);
	}).catch(function(Error) {
		console.log("WebAudio: worklet failed: " + Error);
	});
	var Resume = function() { if (Context.state !== "running" && !Device.Closed) { Context.resume(); } };
	Device.Resume = Resume;
	window.addEventListener("pointerdown", Resume);
	window.addEventListener("keydown", Resume);
	Context.resume();
	return Context.sampleRate | 0;
});

/** UE59 W68: main thread: 1 when the device's worklet node exists (it may still call process and read the ring), else 0 */
EM_JS(int, AudioMixerWebAudio_HasNode, (double StateOffset), {
	var Devices = Module["ueAudioDevices"];
	var Device = Devices && Devices[StateOffset];
	return (Device && Device.Node && Device.Context.state !== "closed") ? 1 : 0;
});

/**
 * UE59 W68 (teardown never closed the AudioContext, so the worklet kept reading the freed ring and each new device
 * added a context and window listeners): main thread: disconnects the node, removes the listeners and closes the context.
 */
EM_JS(void, AudioMixerWebAudio_Destroy, (double StateOffset), {
	var Devices = Module["ueAudioDevices"];
	var Device = Devices && Devices[StateOffset];
	if (!Device) {
		return;
	}
	Device.Closed = true;
	window.removeEventListener("pointerdown", Device.Resume);
	window.removeEventListener("keydown", Device.Resume);
	if (Device.Node) {
		try { Device.Node.disconnect(); } catch (Error) {}
		if (Module["ueAudioNode"] === Device.Node) { delete Module["ueAudioNode"]; }
	}
	if (Module["ueAudioContext"] === Device.Context) { delete Module["ueAudioContext"]; }
	Device.Context.close().catch(function() {});
	delete Devices[StateOffset];
	console.log("WebAudio: context closed");
});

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
			// UE59 W68: the ring and its state words live in one block that teardown frees only once the worklet has stopped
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
			UE_LOG(LogAudioMixerWebAudio, Display, TEXT("WebAudio: context at %d Hz%s"), ContextSampleRate,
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

		/** UE59 W68: the key of this device's record in the page (Module.ueAudioDevices): its state words' address */
		double StateKey() const { return double(UPTRINT(State)); }

		/**
		 * UE59 W68: stop the worklet, close the context, then free the ring. The worklet reads the ring from the
		 * browser's audio thread: it is asked to stop through state word 3 (2 = stop, it answers 3 and returns false), and the
		 * block is freed only after that answer, or when no node exists. Without an answer in 250 ms the block is kept (64 KB):
		 * a leak is safer than a worklet reading freed memory.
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
			UE_LOG(LogAudioMixerWebAudio, Display, TEXT("WebAudio: closed (%s; ring %s)"), How, bSafe ? TEXT("freed") : TEXT("kept"));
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
				Feeder = FRunnableThread::Create(&FeederRunnable, TEXT("WebAudioFeeder"), 128 * 1024, TPri_AboveNormal);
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
			if (Feeder)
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
		/** w173: the project's Wasm target settings (AudioMaxChannels and the rest), as Wasapi and SDL read theirs: the engine
		 *  default of 32 voices culled the collapse's layers (the game sets 96 on Windows) */
		virtual FAudioPlatformSettings GetPlatformSettings() const override
		{
			return FAudioPlatformSettings::GetPlatformSettings(FPlatformProperties::GetRuntimeSettingsClassName());
		}

		virtual void ResumeContext() override {}
		virtual void SuspendContext() override {}

		/** The feeder thread: keeps the ring about three mixer buffers ahead of the worklet */
		uint32 Feed()
		{
			const uint32 Frames = uint32(Staging.Num() / NumChannels);
			const uint32 TargetFill = FMath::Min<uint32>(Frames * 3, RingFrames - Frames);
			double NextLog = FPlatformTime::Seconds() + 10.0;
			while (!bStop.load())
			{
				const uint32 Read = uint32(State[0].load());
				const uint32 Write = uint32(State[1].load());
				if (Write - Read <= TargetFill && bIsDeviceInitialized)
				{
					ReadNextBuffer();
					for (uint32 Frame = 0; Frame < Frames; ++Frame)
					{
						const uint32 Index = ((Write + Frame) & (RingFrames - 1)) * NumChannels;
						Ring[Index] = Staging[Frame * NumChannels];
						Ring[Index + 1] = Staging[Frame * NumChannels + 1];
					}
					State[1].store(int32(Write + Frames));
				}
				else
				{
					FPlatformProcess::SleepNoStats(0.002f);
				}
				if (FPlatformTime::Seconds() >= NextLog)
				{
					NextLog += 10.0;
					UE_LOG(LogAudioMixerWebAudio, Display, TEXT("WebAudio: %u frames played, %u written, %d underruns"),
						uint32(State[0].load()), uint32(State[1].load()), State[2].load());
				}
			}
			return 0;
		}

	private:
		struct FFeederRunnable : public FRunnable
		{
			explicit FFeederRunnable(FMixerPlatformWebAudio* InOwner) : Owner(InOwner) {}
			FMixerPlatformWebAudio* Owner;
			virtual uint32 Run() override { return Owner->Feed(); }
		};
		FFeederRunnable FeederRunnable{ this };
		struct FShared
		{
			std::atomic<int32> State[4];              // frames read, frames written, underruns, running (W68: 2 stop, 3 stopped)
			float Ring[RingFrames * NumChannels];     // stereo frames
		};
		FShared* Shared = nullptr;    // shared with the worklet (UE59 W68: freed by ReleaseShared only)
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
