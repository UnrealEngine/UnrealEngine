// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMixerWasapi.h"
#include "AudioMixerWasapiLog.h"
#include "Features/IModularFeatures.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogAudioMixerWasapi);

class FAudioMixerModuleWasapi : public IAudioDeviceModule
{
public:
	virtual void StartupModule() override
	{
		IAudioDeviceModule::StartupModule();

		FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixer"));
		FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixerCore"));
	}

	virtual bool IsAudioMixerModule() const override
	{
		return true;
	}

	virtual Audio::IAudioMixerPlatformInterface* CreateAudioMixerPlatformInterface() override
	{
		bool bUseWasapiAggregateDevice = false;

		GConfig->GetBool(TEXT("Audio"), TEXT("UseWasapiAggregateDevice"), bUseWasapiAggregateDevice, GEngineIni);

		return new Audio::FAudioMixerWasapi(bUseWasapiAggregateDevice);
	}
};

IMPLEMENT_MODULE(FAudioMixerModuleWasapi, AudioMixerWasapi);
