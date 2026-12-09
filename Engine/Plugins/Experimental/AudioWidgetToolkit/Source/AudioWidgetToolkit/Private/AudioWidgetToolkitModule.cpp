// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
