// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMixerModule.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Modules/ModuleManager.h"

class FAudioMixerModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixerCore"));
		FModuleManager::Get().LoadModuleChecked(TEXT("SignalProcessing"));

		FAudioDeviceManager::SetDefaultAudioDeviceFactory(
			[](IAudioDeviceModule* InModule) -> FAudioDevice*
			{
				return new Audio::FMixerDevice(InModule->CreateAudioMixerPlatformInterface());
			});
	}
};

IMPLEMENT_MODULE(FAudioMixerModule, AudioMixer);
