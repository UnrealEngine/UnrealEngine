// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioMixer.h"
#include "AudioMixerDevice.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

namespace Audio
{
	static int32 NullPlatformNumChannelsCVar = 2;
	FAutoConsoleVariableRef CVarNullPlatformNumChannels(
		TEXT("au.AudioMixerPlatformNull.NumChannels"),
		NullPlatformNumChannelsCVar,
		TEXT("Number of output channels reported by the null audio mixer platform (1-8). Takes effect when the stream is next opened.\n")
		TEXT("Channels follow the default channel order (FL, FR, FC, LFE, SL, SR, BL, BR)."),
		ECVF_Default);

	/**
	 * Platform interface with no hardware behind it. Renders float audio on the
	 * FMixerNullCallback thread at the rate a real device would request it, and discards
	 * the output. Select with AudioMixerModuleName=AudioMixerPlatformNull.
	 */
	class FAudioMixerPlatformNull : public IAudioMixerPlatformInterface
	{
	public:
		//~ Begin IAudioMixerPlatformInterface Interface
		virtual FString GetPlatformApi() const override { return TEXT("Null"); }

		virtual bool InitializeHardware() override
		{
			if (IAudioMixer::ShouldRecycleThreads())
			{
				// Pre-create the null render thread paused, so StartRunningNullDevice() just wakes it.
				CreateNullDeviceThread([] {}, 1.0f, true);
			}

			bInitialized = true;
			return true;
		}

		virtual bool TeardownHardware() override
		{
			StopAudioStream();
			CloseAudioStream();
			bInitialized = false;
			return true;
		}

		virtual bool IsInitialized() const override { return bInitialized; }

		virtual bool GetOutputDeviceInfo(const uint32 InDeviceIndex, FAudioPlatformDeviceInfo& OutInfo) override
		{
			OutInfo = MakeDeviceInfo(GetPlatformSettings().SampleRate);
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
			AudioStreamInfo.DeviceInfo = MakeDeviceInfo(Params.SampleRate);
			AudioStreamInfo.AudioMixer = Params.AudioMixer;
			AudioStreamInfo.NumBuffers = Params.NumBuffers;
			AudioStreamInfo.NumOutputFrames = Params.NumFrames;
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

			// Sets up the output buffer and puts the stream in the Running state.
			BeginGeneratingAudio();
			StartRunningNullDevice();
			return true;
		}

		virtual bool StopAudioStream() override
		{
			if (AudioStreamInfo.StreamState != EAudioOutputStreamState::Running)
			{
				return false;
			}

			if (bIsUsingNullDevice)
			{
				StopRunningNullDevice();
			}

			StopGeneratingAudio();
			check(AudioStreamInfo.StreamState == EAudioOutputStreamState::Stopped);
			return true;
		}

		virtual FAudioPlatformDeviceInfo GetPlatformDeviceInfo() const override { return AudioStreamInfo.DeviceInfo; }

		virtual FString GetDefaultDeviceName() override { return DeviceName; }

		virtual FAudioPlatformSettings GetPlatformSettings() const override
		{
			return FAudioPlatformSettings::GetPlatformSettings(FPlatformProperties::GetRuntimeSettingsClassName());
		}
		//~ End IAudioMixerPlatformInterface Interface

	private:
		static FAudioPlatformDeviceInfo MakeDeviceInfo(int32 InSampleRate)
		{
			const int32 NumChannels = FMath::Clamp(NullPlatformNumChannelsCVar, 1, AUDIO_MIXER_MAX_OUTPUT_CHANNELS);

			FAudioPlatformDeviceInfo Info;
			Info.Name = DeviceName;
			Info.DeviceId = DeviceName;
			Info.SampleRate = InSampleRate;
			Info.NumChannels = NumChannels;
			for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
			{
				EAudioMixerChannel::Type ChannelType = EAudioMixerChannel::Unknown;
				GetChannelTypeAtIndex(ChannelIndex, ChannelType);
				Info.OutputChannelArray.Add(ChannelType);
			}
			Info.Format = EAudioMixerStreamDataFormat::Float;
			Info.bIsSystemDefault = true;
			return Info;
		}

		static inline const TCHAR* DeviceName = TEXT("Null Audio Device");

		bool bInitialized = false;
	};

	class FAudioMixerPlatformNullModule : public IAudioDeviceModule
	{
	public:
		virtual bool IsAudioMixerModule() const override { return true; }

		virtual void StartupModule() override
		{
			IAudioDeviceModule::StartupModule();

			FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixerCore"));
		}

		virtual FAudioDevice* CreateAudioDevice() override
		{
			return new FMixerDevice(CreateAudioMixerPlatformInterface());
		}

		virtual IAudioMixerPlatformInterface* CreateAudioMixerPlatformInterface() override
		{
			return new FAudioMixerPlatformNull();
		}
	};
}

IMPLEMENT_MODULE(Audio::FAudioMixerPlatformNullModule, AudioMixerPlatformNull);
