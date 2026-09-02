// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioWidgetToolkitTestsModule.h"
#include "Modules/ModuleManager.h"

namespace UE::Audio::WidgetToolkit::Tests
{
	void FAudioWidgetToolkitTestsModule::StartupModule()
	{
	}

	void FAudioWidgetToolkitTestsModule::ShutdownModule()
	{
	}
}

IMPLEMENT_MODULE(UE::Audio::WidgetToolkit::Tests::FAudioWidgetToolkitTestsModule, AudioWidgetToolkitTests)
