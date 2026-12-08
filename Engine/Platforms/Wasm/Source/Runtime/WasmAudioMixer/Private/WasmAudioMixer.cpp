// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMixer.h"
#include "Modules/ModuleManager.h"

#include <AL/al.h>
#include <AL/alc.h>

namespace Audio
{

#define FORCE_FREQ 24000

class FWasmAudioMixer : public IAudioMixerPlatformInterface
{

public:

	FWasmAudioMixer()
	{
		bIsInitialized = false;
	}
	
	~FWasmAudioMixer()
	{
		
	}

	//~ Begin IAudioMixerPlatformInterface
	virtual FString GetPlatformApi() const override 
	{
		return TEXT("OpenAL"); 
	}
	
	virtual bool InitializeHardware() override
	{
		int MajorVer, MinorVer;
		alcGetIntegerv(nullptr, ALC_MAJOR_VERSION, 1, &MajorVer);
		alcGetIntegerv(nullptr, ALC_MINOR_VERSION, 1, &MinorVer);
		check(MajorVer == 1);
		UE_LOGF(LogAudioMixer, Log, "ALC version: %i.%i", MajorVer, MinorVer);

		DeviceName = alcGetString(nullptr, ALC_DEFAULT_DEVICE_SPECIFIER);		
		UE_LOGF(LogAudioMixer, Log, "ALC device name:", *DeviceName);

		Device = alcOpenDevice(nullptr);
		if (Device == nullptr)
		{
			UE_LOGF(LogAudioMixer, Error, "alcOpenDevice failed\n", *DeviceName);
			return false;
		}
		ALCint Settings[] = 
		{
			ALC_FREQUENCY, FORCE_FREQ,
			0, 0,
		};
		Context = alcCreateContext(Device, Settings);
		if (Context == nullptr)
		{
			UE_LOGF(LogAudioMixer, Error, "alcCreateContext failed\n", *DeviceName);
			return false;
		}
		
		if (alcMakeContextCurrent(Context) == false)
		{
			UE_LOGF(LogAudioMixer, Error, "alcMakeContextCurrent failed\n", *DeviceName);
			return false;
		}

		UE_LOGF(LogAudioMixer, Error, "OpenAL version: %s", alGetString(AL_VERSION));
		UE_LOGF(LogAudioMixer, Error, "OpenAL vendor: %s", alGetString(AL_VENDOR));
		UE_LOGF(LogAudioMixer, Error, "OpenAL renderer: %s", alGetString(AL_RENDERER));

		
		// we just listen at 0,0,0 (and source there to, since UE will do all the actual logic)
		ALfloat ListenerPos[] = {0.0, 0.0, 1.0};
		ALfloat ListenerVel[] = {0.0, 0.0, 0.0};
		ALfloat ListenerOri[] = {0.0, 0.0, -1.0, 0.0, 1.0, 0.0};

		alListenerfv(AL_POSITION, ListenerPos);
		alListenerfv(AL_VELOCITY, ListenerVel);
		alListenerfv(AL_ORIENTATION, ListenerOri);
		alListenerf(AL_GAIN, 1.0);
		
		bIsInitialized = true;
		return true;
	}
	
	virtual bool TeardownHardware() override
	{
		bIsInitialized = false;
		
		alcMakeContextCurrent(nullptr);
		alcDestroyContext(Context);
		alcCloseDevice(Device);
		return true;
	}
	
	virtual bool IsInitialized() const override
	{
		return bIsInitialized;
	}
	
	virtual void OnHardwareUpdate()
	{
		if (AudioStreamInfo.StreamState == EAudioOutputStreamState::Running)
		{
			ALint AttachedBuffer;
			alGetSourcei(Source, AL_BUFFER, &AttachedBuffer);
			
			
			ALint NumProcessed=-1;
			alGetSourcei(Source, AL_BUFFERS_PROCESSED, &NumProcessed);
			
			if (NumProcessed > 0)
			{
				ALuint Unqueued[4];
				alSourceUnqueueBuffers(Source, NumProcessed, Unqueued);
//				printf("Wasm Audio: Next, procssed %d buffers!\n", NumProcessed);
				for (ALint Index = 0; Index < NumProcessed; Index++)
				{
					Buffers.Add(Unqueued[Index]);
					ReadNextBuffer();
				}
			}
		}
	}
	
	virtual bool GetNumOutputDevices(uint32& OutNumOutputDevices) override
	{
		OutNumOutputDevices = 1;
		return true;
	}
	
	virtual bool GetOutputDeviceInfo(const uint32 InDeviceIndex, FAudioPlatformDeviceInfo& OutInfo) override
	{
		OutInfo.Name = DeviceName;
		OutInfo.DeviceId = 0;
		OutInfo.bIsSystemDefault = true;
		
		// @todo wasm: can emscripten query device? AL doesn't have a way
		//   or, allow specifiying desired output in .ini
		OutInfo.SampleRate = FORCE_FREQ;//48000;//AndroidThunkCpp_GetMetaDataInt(TEXT("audiomanager.optimalSampleRate"));
		OutInfo.NumChannels = 2;
		OutInfo.Format = EAudioMixerStreamDataFormat::Int16;
		OutInfo.OutputChannelArray.SetNum(2);
		OutInfo.OutputChannelArray[0] = EAudioMixerChannel::FrontLeft;
		OutInfo.OutputChannelArray[1] = EAudioMixerChannel::FrontRight;
		return true;
	}
	
	virtual bool GetDefaultOutputDeviceIndex(uint32& OutDefaultDeviceIndex) const override
	{
		OutDefaultDeviceIndex = 0;
		return true;
	}
	
	virtual bool OpenAudioStream(const FAudioMixerOpenStreamParams& Params) override
	{
		if (!bIsInitialized || AudioStreamInfo.StreamState != EAudioOutputStreamState::Closed)
		{
			return false;
		}

		OpenStreamParams = Params;

		AudioStreamInfo.Reset();

		AudioStreamInfo.OutputDeviceIndex = 0;
		AudioStreamInfo.NumOutputFrames = OpenStreamParams.NumFrames;
		AudioStreamInfo.NumBuffers = FMath::Max(OpenStreamParams.NumBuffers, 4);
		AudioStreamInfo.AudioMixer = OpenStreamParams.AudioMixer;

		if (!GetOutputDeviceInfo(AudioStreamInfo.OutputDeviceIndex, AudioStreamInfo.DeviceInfo))
		{
			return false;
		}
		
		AudioStreamInfo.DeviceInfo.SampleRate = OpenStreamParams.SampleRate;

		FAudioPlatformSettings PlatformSettings = GetPlatformSettings();

		// Set up circular buffer between our rendering buffer size and the device's buffer size.
		// Since we are only using this circular buffer on a single thread, we do not need to add extra slack.
		NumSamplesPerRenderCallback = OpenStreamParams.NumFrames * AudioStreamInfo.DeviceInfo.NumChannels;
		NumSamplesPerDeviceCallback = PlatformSettings.CallbackBufferFrameSize * AudioStreamInfo.DeviceInfo.NumChannels;		
//		const int32 MaxCircularBufferCapacity = FMath::Max<int32>(NumSamplesPerRenderCallback, NumSamplesPerDeviceCallback) * 2;
//		CircularOutputBuffer.SetCapacity(MaxCircularBufferCapacity);

		// create the n-buffers
		Buffers.AddZeroed(AudioStreamInfo.NumBuffers);
		alGenBuffers(Buffers.Num(), Buffers.GetData());
		check(alGetError() == AL_NO_ERROR);
		
		alGenSources(1, &Source);
		check(alGetError() == AL_NO_ERROR);
		
		printf("WasmAudio: Opened Audio Stream....\n");
		return true;
	}
	
	virtual bool CloseAudioStream() override
	{
		printf("WasmAudio: Closing stream....\n");
		if (Buffers.Num())
		{
			alDeleteBuffers(Buffers.Num(), Buffers.GetData());
			Buffers.Empty();
		}

		alDeleteSources(1, &Source);
		return true;
	}
	
	virtual bool StartAudioStream() override
	{
		BeginGeneratingAudio();
		// pre queue up an extra buffer
		ReadNextBuffer();

		alSourcePlay(Source);
		
		printf("WasmAudio: Started Audio Stream....\n");
		return true;
	}
	
	virtual bool StopAudioStream() override
	{
		printf("WasmAudio: Stopping stream....\n");
		if(!bIsInitialized || AudioStreamInfo.StreamState != EAudioOutputStreamState::Running)
		{
			return false;
		}

		if (AudioStreamInfo.StreamState != EAudioOutputStreamState::Stopped)
		{
			// set the player's state to stopped
			alSourceStop(Source);

			if (AudioStreamInfo.StreamState == EAudioOutputStreamState::Running)
			{
				StopGeneratingAudio();
			}

			check(AudioStreamInfo.StreamState == EAudioOutputStreamState::Stopped);
		}

		return true;
	}
	
	virtual FAudioPlatformDeviceInfo GetPlatformDeviceInfo() const override
	{
		return AudioStreamInfo.DeviceInfo;
	}
	
	virtual void SubmitBuffer(const uint8* Buffer) override
	{
		// get an avilable buffer
		
		ALuint BufferToUse = Buffers[0];
		Buffers.RemoveAtSwap(0);
		
		// copy the data into the next buffer
		alBufferData(BufferToUse, AL_FORMAT_STEREO16, Buffer, NumSamplesPerRenderCallback * 2, AudioStreamInfo.DeviceInfo.SampleRate);
		check(alGetError() == AL_NO_ERROR);

		// enqueue it		
		alSourceQueueBuffers(Source, 1, &BufferToUse);
		check(alGetError() == AL_NO_ERROR);

		// in case it played through the buffers before we queue more, the state would go to stopped, so make sure
		// it's playing		
		alSourcePlay(Source);
	}
	
	virtual FString GetDefaultDeviceName() override
	{
		return DeviceName;
	}
	
	virtual FAudioPlatformSettings GetPlatformSettings() const override
	{
#if WITH_ENGINE
		FAudioPlatformSettings Settings = FAudioPlatformSettings::GetPlatformSettings(FPlatformProperties::GetRuntimeSettingsClassName());
		// @todo fix up .ini file to not need this
		Settings.CallbackBufferFrameSize *= 8;
		Settings.SampleRate = FORCE_FREQ;
		return Settings;
#else
		return FAudioPlatformSettings();
#endif //WITH_ENGINE
	}
	
	virtual void SuspendContext() override
	{
		
	}
	
	virtual void ResumeContext() override
	{
		
	}
	//~ End IAudioMixerPlatformInterface
	
private:
	bool bIsInitialized;

	FString DeviceName;
	
	ALCdevice* Device;
	ALCcontext* Context;
	
	ALuint Source;
	TArray<ALuint> Buffers;
	
	int32 NumSamplesPerRenderCallback;
	int32 NumSamplesPerDeviceCallback;
};

}



class FWasmAudioMixerModule : public IAudioDeviceModule
{
public:
	
	virtual void StartupModule() override
	{
		printf("FWasmAudioMixerModule::Startup\n");
		IAudioDeviceModule::StartupModule();

		FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixerCore"));
	}

	virtual bool IsAudioMixerModule() const override { return true; }

	virtual Audio::IAudioMixerPlatformInterface* CreateAudioMixerPlatformInterface() override
	{
		printf("FWasmAudioMixerModule::CreateAudioMixerPlatformInterface");
		return new Audio::FWasmAudioMixer();
	}
};

IMPLEMENT_MODULE(FWasmAudioMixerModule, WasmAudioMixer);
