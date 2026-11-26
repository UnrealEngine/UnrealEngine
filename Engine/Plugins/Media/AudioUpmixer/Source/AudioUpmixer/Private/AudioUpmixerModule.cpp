// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

/** Loads the signal processing module, which registers the FFT algorithms that the upmixer uses. */
class FAudioUpmixerModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Loading it here lets FAudioUpmixer instances be created on any thread.
		FModuleManager::Get().LoadModuleChecked("SignalProcessing");
	}
};

IMPLEMENT_MODULE(FAudioUpmixerModule, AudioUpmixer);
