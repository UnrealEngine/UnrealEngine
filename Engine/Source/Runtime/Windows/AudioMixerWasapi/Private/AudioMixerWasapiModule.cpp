// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMixerWasapiModule.h"
#include "AudioMixerWasapi.h"
#include "AudioMixerWasapiLog.h"
#include "Features/IModularFeatures.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogAudioMixerWasapi);

namespace Audio
{
	// AudioMixerWasapiDeviceListener.cpp
	void ReleaseWasapiNotificationClient();
}

void FAudioMixerModuleWasapi::StartupModule()
{
	IAudioDeviceModule::StartupModule();

	FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixer"));
	FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixerCore"));
	FModuleManager::Get().LoadModuleChecked(TEXT("WindowsMMDeviceEnumeration"));
}

void FAudioMixerModuleWasapi::ShutdownModule()
{
	// The shared device-notification client goes with the module at exit, while COM and MMDevAPI are loaded
	// Only at engine exit: a module unloaded or abandoned while the engine runs (hot reload) leaves its mixers' client alone
	if (IsEngineExitRequested())
	{
		Audio::ReleaseWasapiNotificationClient();
	}

	IAudioDeviceModule::ShutdownModule();
}

bool FAudioMixerModuleWasapi::IsAudioMixerModule() const
{
	return true;
}

Audio::IAudioMixerPlatformInterface* FAudioMixerModuleWasapi::CreateAudioMixerPlatformInterface()
{
	return new Audio::FAudioMixerWasapi();
}

#if PLATFORM_WINDOWS
IMPLEMENT_MODULE(FAudioMixerModuleWasapi, AudioMixerWasapi);
#endif //PLATFORM_WINDOWS
