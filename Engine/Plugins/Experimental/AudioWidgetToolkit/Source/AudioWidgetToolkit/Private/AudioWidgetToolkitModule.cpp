// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioWidgetToolkitModule.h"

#include "AudioWidgetToolkitLog.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogAudioWidgetToolkit);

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
