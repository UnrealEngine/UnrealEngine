// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
