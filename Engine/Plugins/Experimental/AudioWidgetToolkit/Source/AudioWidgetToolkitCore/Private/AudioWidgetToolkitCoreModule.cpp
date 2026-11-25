// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioWidgetToolkitCoreModule.h"

#include "Modules/ModuleManager.h"
#include "Utils/AudioToolkitCoreStyle.h"

namespace UE::Audio::WidgetToolkit
{
	void FAudioWidgetToolkitCoreModule::StartupModule()
	{
		CoreStyle::Register();
	}

	void FAudioWidgetToolkitCoreModule::ShutdownModule()
	{
		CoreStyle::Unregister();
	}
}

IMPLEMENT_MODULE(UE::Audio::WidgetToolkit::FAudioWidgetToolkitCoreModule, AudioWidgetToolkitCore)
