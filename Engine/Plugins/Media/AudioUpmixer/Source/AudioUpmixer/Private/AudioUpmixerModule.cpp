// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
