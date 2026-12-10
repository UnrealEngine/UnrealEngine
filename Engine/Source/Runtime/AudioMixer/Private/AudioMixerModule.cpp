// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioMixerModule.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "DSP/AudioBufferLifetime.h"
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

		DeviceCreatedHandle = FAudioDeviceManagerDelegates::OnAudioDeviceCreated.AddLambda([](const Audio::FDeviceId InDeviceId)
		{
			if (FAudioDeviceManager* Manager = FAudioDeviceManager::Get())
			{
				if (FAudioDevice* Device = Manager->GetAudioDeviceRaw(InDeviceId))
				{
					// Driven by rendering, not the game thread, which can stall for seconds in a load. The pool is global, and
					// however many devices call this it starts at most one reclaim per interval.
					Device->AddPostRenderDelegate(FOnAudioDevicePostRender::FDelegate::CreateLambda([](const FAudioDeviceRenderInfo&)
					{
						Audio::AudioBufferMemory::ReclaimPoolIfDue();
					}));
				}
			}
		});
	}

	virtual void ShutdownModule() override
	{
		FAudioDeviceManagerDelegates::OnAudioDeviceCreated.Remove(DeviceCreatedHandle);
	}

private:
	FDelegateHandle DeviceCreatedHandle;
};

IMPLEMENT_MODULE(FAudioMixerModule, AudioMixer);
