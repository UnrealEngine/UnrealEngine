// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Misc/DelayedAutoRegister.h"
#include "DownlinkBandwidthManager.h"

// DownlinkBandwidthManager module
// Central service for dividing available downlink bandwidth across systems.
// Provides per-profile and per-socket throttling, driven by INI config,
// so HTTP/streaming subsystems can share bandwidth fairly by priority.

class FDownlinkBandwidthManagerModule : public IModuleInterface
{
	void StartupModule() override
	{
		// Initialize() uses UDownlinkBandwidthManagerConfig's CDO properties which cannot be loaded from config
		// until the class is registered correctly, and this is too early. By delaying until the object system is 
		// ready, we know the CDO can be can be used safely
		FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase::ObjectSystemReady, []()
		{
			FDownlinkBandwidthManager::Get().Initialize();
		});
	}

	void ShutdownModule() override
	{
		FDownlinkBandwidthManager::Get().Shutdown();
	}
};

IMPLEMENT_MODULE(FDownlinkBandwidthManagerModule, DownlinkBandwidthManager)