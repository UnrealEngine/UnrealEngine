// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioInsightsTestsModule.h"
#include "Modules/ModuleManager.h"

namespace UE::Audio::Insights::Tests
{
	void FAudioInsightsTestsModule::StartupModule()
	{
	}

	void FAudioInsightsTestsModule::ShutdownModule()
	{
	}
}

IMPLEMENT_MODULE(UE::Audio::Insights::Tests::FAudioInsightsTestsModule, AudioInsightsTests)
