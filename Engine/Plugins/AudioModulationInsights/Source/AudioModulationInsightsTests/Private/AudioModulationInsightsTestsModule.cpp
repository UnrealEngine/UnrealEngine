// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioModulationInsightsTestsModule.h"
#include "Modules/ModuleManager.h"

namespace AudioModulationInsights::Tests
{
	void FAudioModulationInsightsTestsModule::StartupModule()
	{
	}

	void FAudioModulationInsightsTestsModule::ShutdownModule()
	{
	}
}

IMPLEMENT_MODULE(AudioModulationInsights::Tests::FAudioModulationInsightsTestsModule, AudioModulationInsightsTests)
