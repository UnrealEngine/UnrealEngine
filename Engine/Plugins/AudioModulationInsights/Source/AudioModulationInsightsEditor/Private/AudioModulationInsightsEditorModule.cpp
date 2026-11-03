// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioModulationInsightsEditorModule.h"
#include "Modules/ModuleManager.h"

namespace AudioModulationInsights::Editor
{
	void FAudioModulationInsightsEditorModule::StartupModule()
	{
	}

	void FAudioModulationInsightsEditorModule::ShutdownModule()
	{
	}
}

IMPLEMENT_MODULE(AudioModulationInsights::Editor::FAudioModulationInsightsEditorModule, AudioModulationInsightsEditor)
