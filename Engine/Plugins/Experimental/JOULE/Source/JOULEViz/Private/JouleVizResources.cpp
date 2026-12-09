// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULE/Viz/JouleVizResources.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Templates/SharedPointer.h"

static constexpr const TCHAR* GJouleVizPluginName = TEXT("JOULE");
static constexpr const TCHAR* GJouleVizPluginDir = TEXT("Plugins/Experimental/JOULE");

JOULE::FJouleVizResources JOULE::FJouleVizResources::Locate()
{
	FString ResourcesDir;
	if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(GJouleVizPluginName))
	{
		ResourcesDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"));
	}

	// A program without the plugin loaded reaches the files by their engine path
	if (ResourcesDir.IsEmpty() || !FPaths::DirectoryExists(ResourcesDir))
	{
		ResourcesDir = FPaths::Combine(FPaths::EngineDir(), GJouleVizPluginDir, TEXT("Resources"));
	}

	FJouleVizResources Out;
	Out.ViewerDir = FPaths::Combine(ResourcesDir, TEXT("viewer"));

	return Out;
}
