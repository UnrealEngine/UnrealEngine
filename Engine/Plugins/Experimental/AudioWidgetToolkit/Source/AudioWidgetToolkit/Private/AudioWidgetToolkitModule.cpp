// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioWidgetToolkitModule.h"

#include "Modules/ModuleManager.h"

namespace UE::Audio::WidgetToolkit
{
	void FAudioWidgetToolkitModule::StartupModule()
	{
	}

	void FAudioWidgetToolkitModule::ShutdownModule()
	{
	}
}

IMPLEMENT_MODULE(UE::Audio::WidgetToolkit::FAudioWidgetToolkitModule, AudioWidgetToolkit)
