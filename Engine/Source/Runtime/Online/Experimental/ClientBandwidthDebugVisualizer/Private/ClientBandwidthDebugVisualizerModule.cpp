// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Misc/CoreDelegates.h"
#include "ClientBandwidthDebugVisualizer.h"

// ClientBandwidthDebugVisualizer module
// Debug Visualizer for client side bandwidth data

class FClientBandwidthDebugVisualizerModule : public IModuleInterface
{
	void StartupModule() override
	{
		UClientBandwidthDebugVisualizer::Get().Initialize();
		bVisualizerInitialized = true;
		FCoreDelegates::OnPreExit.AddRaw(this, &FClientBandwidthDebugVisualizerModule::ShutdownVisualizer);
	}

	void ShutdownModule() override
	{
		FCoreDelegates::OnPreExit.RemoveAll(this);
		ShutdownVisualizer();
	}

	void ShutdownVisualizer()
	{
		if (bVisualizerInitialized)
		{
			bVisualizerInitialized = false;
			UClientBandwidthDebugVisualizer::Get().Shutdown();
		}
	}

	bool bVisualizerInitialized = false;
};

IMPLEMENT_MODULE(FClientBandwidthDebugVisualizerModule, ClientBandwidthDebugVisualizer)
