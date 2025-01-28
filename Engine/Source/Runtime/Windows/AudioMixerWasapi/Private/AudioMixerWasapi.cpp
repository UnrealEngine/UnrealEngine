// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMixerWasapi.h"
#include "WasapiAudioUtils.h"
#include "WasapiDefaultDeviceMgr.h"
#include "WasapiAggregateDeviceMgr.h"

namespace Audio
{
	FAudioMixerWasapi::FAudioMixerWasapi(const bool bInUseAggregateDevice) :
		bUseWasapiAggregateDevice(bInUseAggregateDevice)
	{
		if (bUseWasapiAggregateDevice)
		{
			ensure(DeviceManager = MakeUnique<FWasapiAggregateDeviceMgr>());
		}
		else
		{
			ensure(DeviceManager = MakeUnique<FWasapiDefaultDeviceMgr>());
		}
	}

	FAudioMixerWasapi::~FAudioMixerWasapi()
	{
	}

	bool FAudioMixerWasapi::InitializeHardware()
	{
		SCOPED_NAMED_EVENT(FAudioMixerWasapi_InitializeHardware, FColor::Blue);

		RegisterDeviceChangedListener();

		FAudioPlatformSettings EngineSettings = GetPlatformSettings();

		TArray<FWasapiRenderStreamParams> StreamParams;
		if (!InitStreamParams(AUDIO_MIXER_DEFAULT_DEVICE_INDEX, EngineSettings.CallbackBufferFrameSize, EngineSettings.NumBuffers, EngineSettings.SampleRate, StreamParams))
		{
			AUDIO_PLATFORM_LOG_ONCE(TEXT("FAudioMixerWasapi::InitializeHardware InitStreamParams() failed"), Warning);
			return false;
		}

		TFunction<void()> ReadNextBufferCallback = [this]() { ReadNextBuffer(); };
		if (!ensure(DeviceManager && DeviceManager->InitializeHardware(StreamParams, ReadNextBufferCallback)))
		{
			AUDIO_PLATFORM_LOG_ONCE(TEXT("FAudioMixerWasapi::InitializeHardware InitializeHardware() failed"), Warning);
			return false;
		}

		return true;
	}

	bool FAudioMixerWasapi::TeardownHardware()
	{
		if (!bIsInitialized)
		{
			AUDIO_PLATFORM_LOG_ONCE(TEXT("FAudioMixerWasapi::TeardownHardware failed...not initialized."), Warning);
			return false;
		}

		if (DeviceManager.IsValid() && !DeviceManager->TeardownHardware())
		{
			AUDIO_PLATFORM_LOG_ONCE(TEXT("FAudioMixerWasapi::TeardownHardware DeviceManager->TeardownHardware() failed."), Warning);
			return false;
		}

		bIsInitialized = false;

		return true;
	}

	bool FAudioMixerWasapi::IsInitialized() const
	{
		return bIsInitialized && DeviceManager.IsValid() && DeviceManager->IsInitialized();
	}

	int32 FAudioMixerWasapi::GetNumFrames(const int32 InNumReqestedFrames)
	{
		if (DeviceManager.IsValid())
		{
			return DeviceManager->GetNumFrames(InNumReqestedFrames);
		}

		return InNumReqestedFrames;
	}

	bool FAudioMixerWasapi::GetNumOutputDevices(uint32& OutNumOutputDevices)
	{
		SCOPED_NAMED_EVENT(FAudioMixerWasapi_GetNumOutputDevices, FColor::Blue);

		OutNumOutputDevices = 0;

		if (IAudioPlatformDeviceInfoCache* Cache = GetDeviceInfoCache())
		{
			OutNumOutputDevices = Cache->GetAllActiveOutputDevices().Num();
			return true;
		}
		else
		{
			AUDIO_PLATFORM_LOG_ONCE(TEXT("FAudioMixerWasapi device cache not initialized"), Warning);
			return false;
		}
	}

	bool FAudioMixerWasapi::GetOutputDeviceInfo(const uint32 InDeviceIndex, FAudioPlatformDeviceInfo& OutInfo)
	{
		SCOPED_NAMED_EVENT(FAudioMixerWasapi_GetOutputDeviceInfo, FColor::Blue);

		if (IAudioPlatformDeviceInfoCache* Cache = GetDeviceInfoCache())
		{
			if (InDeviceIndex == AUDIO_MIXER_DEFAULT_DEVICE_INDEX)
			{
				if (TOptional<FAudioPlatformDeviceInfo> Defaults = Cache->FindDefaultOutputDevice())
				{
					OutInfo = *Defaults;
					return true;
				}
			}
			else
			{
				TArray<FAudioPlatformDeviceInfo> ActiveDevices = Cache->GetAllActiveOutputDevices();
				if (ActiveDevices.IsValidIndex(InDeviceIndex))
				{
					OutInfo = ActiveDevices[InDeviceIndex];
					return true;
				}
			}
		}

		return false;
	}

	FString FAudioMixerWasapi::GetCurrentDeviceName() const
	{
		return AudioStreamInfo.DeviceInfo.Name;
	}

	bool FAudioMixerWasapi::GetDefaultOutputDeviceIndex(uint32& OutDefaultDeviceIndex) const
	{
		OutDefaultDeviceIndex = AUDIO_MIXER_DEFAULT_DEVICE_INDEX;
		return true;
	}

	bool FAudioMixerWasapi::InitStreamParams(const uint32 InDeviceIndex, const int32 InNumBufferFrames, const int32 InNumBuffers, const int32 InSampleRate, TArray<FWasapiRenderStreamParams>& OutParams)
	{
		SCOPED_NAMED_EVENT(FAudioMixerWasapi_InitStreamParams, FColor::Blue);

		FAudioPlatformDeviceInfo DeviceInfo;
		if (!GetOutputDeviceInfo(InDeviceIndex, DeviceInfo))
		{
			UE_LOG(LogAudioMixer, Error, TEXT("FAudioMixerWasapi::InitStreamParams unable to find default device"));
			return false;
		}

		if (bUseWasapiAggregateDevice)
		{
			if (IAudioPlatformDeviceInfoCache* Cache = GetDeviceInfoCache())
			{
				FName DeviceId = *DeviceInfo.DeviceId;
				TArray<FAudioPlatformDeviceInfo> AggregateDevice = Cache->GetAggregateDeviceInfo(DeviceId);

				for (const FAudioPlatformDeviceInfo& AggregateDeviceInfo : AggregateDevice)
				{
					TComPtr<IMMDevice> MMDevice = GetMMDevice(AggregateDeviceInfo.DeviceId);
					if (!MMDevice)
					{
						UE_LOG(LogAudioMixer, Error, TEXT("FAudioMixerWasapi::InitStreamParams null MMDevice"));
						return false;
					}

					OutParams.Emplace(FWasapiRenderStreamParams(MMDevice, AggregateDeviceInfo, InNumBufferFrames, InNumBuffers, InSampleRate));
				}
			}
		}
		else
		{
			TComPtr<IMMDevice> MMDevice = GetMMDevice(DeviceInfo.DeviceId);
			if (!MMDevice)
			{
				UE_LOG(LogAudioMixer, Error, TEXT("FAudioMixerWasapi::InitStreamParams null MMDevice"));
				return false;
			}

			OutParams.Emplace(FWasapiRenderStreamParams(MMDevice, DeviceInfo, InNumBufferFrames, InNumBuffers, InSampleRate));
		}

		return true;
	}

	bool FAudioMixerWasapi::OpenAudioStream(const FAudioMixerOpenStreamParams& Params)
	{
		SCOPED_NAMED_EVENT(FAudioMixerWasapi_OpenAudioStream, FColor::Green);

		OpenStreamParams = Params;

		AudioStreamInfo.Reset();

		AudioStreamInfo.OutputDeviceIndex = OpenStreamParams.OutputDeviceIndex;
		AudioStreamInfo.NumOutputFrames = OpenStreamParams.NumFrames;
		AudioStreamInfo.NumBuffers = OpenStreamParams.NumBuffers;
		AudioStreamInfo.AudioMixer = OpenStreamParams.AudioMixer;

		TArray<FWasapiRenderStreamParams> StreamParams;
		if (!InitStreamParams(OpenStreamParams.OutputDeviceIndex, OpenStreamParams.NumFrames, OpenStreamParams.NumBuffers, OpenStreamParams.SampleRate, StreamParams))
		{
			return false;
		}

		// Adopt the first device info. In the case of an aggregate device, all of the sub-devices will
		// be identical because they belong to the same physical device.
		AudioStreamInfo.DeviceInfo = StreamParams[0].HardwareDeviceInfo;

		// Assign the total number of direct out channels based on the device manager. For WasapiDefaultDeviceMgr this will be 0 
		// and for WasapiAggregateDeviceMgr this will be the total of all the channels less the main outs (first 8 channels).
		AudioStreamInfo.DeviceInfo.NumDirectOutChannels = DeviceManager->GetNumDirectOutChannels();
		
		if (!ensure(DeviceManager.IsValid() && DeviceManager->OpenAudioStream(StreamParams)))
		{
			UE_LOG(LogAudioMixer, Error, TEXT("FAudioMixerWasapi::OpenAudioStream DeviceManager->OpenAudioStream() failed"));
			return false;
		}

		bIsInitialized = true;

		UE_LOG(LogAudioMixer, Display, TEXT("FAudioMixerWasapi initialized: SampleRate=%d NumChannels=%d NumDirectOutChannels=%d AggregateMode=%d"), 
			OpenStreamParams.SampleRate, AudioStreamInfo.DeviceInfo.NumChannels, AudioStreamInfo.DeviceInfo.NumDirectOutChannels, bUseWasapiAggregateDevice);

		return true;
	}

	bool FAudioMixerWasapi::CloseAudioStream()
	{
		if (!bIsInitialized || AudioStreamInfo.StreamState == EAudioOutputStreamState::Closed)
		{
			return false;
		}

		if (!DeviceManager->CloseAudioStream())
		{
			return false;
		}

		AudioStreamInfo.StreamState = EAudioOutputStreamState::Closed;

		return true;
	}

	bool FAudioMixerWasapi::StartAudioStream()
	{
		if (IsInitialized() && DeviceManager->StartAudioStream())
		{
			BeginGeneratingAudio();

			AudioStreamInfo.StreamState = EAudioOutputStreamState::Running;

			return true;
		}

		return false;
	}

	bool FAudioMixerWasapi::StopAudioStream()
	{
		if (!bIsInitialized)
		{
			AUDIO_PLATFORM_LOG_ONCE(TEXT("FAudioMixerWasapi::StopAudioStream() not initialized."), Warning);
			return false;
		}

		if (AudioStreamInfo.StreamState != EAudioOutputStreamState::Stopped && AudioStreamInfo.StreamState != EAudioOutputStreamState::Closed)
		{
			if (AudioStreamInfo.StreamState == EAudioOutputStreamState::Running)
			{
				StopGeneratingAudio();
			}

			if (DeviceManager.IsValid())
			{
				DeviceManager->StopAudioStream();
			}

			check(AudioStreamInfo.StreamState == EAudioOutputStreamState::Stopped);
		}

		return true;
	}

	FAudioPlatformDeviceInfo FAudioMixerWasapi::GetPlatformDeviceInfo() const
	{
		return AudioStreamInfo.DeviceInfo;
	}

	void FAudioMixerWasapi::SubmitBuffer(const uint8* InBuffer)
	{
		SCOPED_NAMED_EVENT(FAudioMixerWasapi_SubmitBuffer, FColor::Blue);

		if (DeviceManager.IsValid())
		{
			DeviceManager->SubmitBuffer(InBuffer, OpenStreamParams.NumFrames);
		}
	}

	void FAudioMixerWasapi::SubmitDirectOutBuffer(const int32 InDirectOutIndex, const FAlignedFloatBuffer& InBuffer)
	{
		SCOPED_NAMED_EVENT(FAudioMixerWasapi_SubmitDirectOutBuffer, FColor::Green);
		
		if (DeviceManager.IsValid())
		{
			DeviceManager->SubmitDirectOutBuffer(InDirectOutIndex, InBuffer);
		}
	}

	FString FAudioMixerWasapi::GetDefaultDeviceName()
	{
		return FString();
	}

	FAudioPlatformSettings FAudioMixerWasapi::GetPlatformSettings() const
	{
#if WITH_ENGINE
		return FAudioPlatformSettings::GetPlatformSettings(FPlatformProperties::GetRuntimeSettingsClassName());
#else
		return FAudioPlatformSettings();
#endif // WITH_ENGINE
	}

	IAudioPlatformDeviceInfoCache* FAudioMixerWasapi::GetDeviceInfoCache() const
	{
		return DeviceInfoCache.Get();
	}
}
