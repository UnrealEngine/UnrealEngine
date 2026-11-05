// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

// BandwidthDebugDelegates module
// Debug Visualizer for client side bandwidth data

class FBandwidthDebugDelegatesModule : public IModuleInterface
{
	void StartupModule() override
	{
		ClientBandwidthDebugger = FModuleManager::Get().LoadModule("ClientBandwidthDebugVisualizer");
	}

	void ShutdownModule() override
	{
		FModuleManager::Get().UnloadModule("ClientBandwidthDebugVisualizer", true);
		ClientBandwidthDebugger = nullptr;
	}

	IModuleInterface* ClientBandwidthDebugger = nullptr;
};

IMPLEMENT_MODULE(FBandwidthDebugDelegatesModule, BandwidthDebugDelegates)