// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "PluginDescriptor.h"

namespace UE::Localization::Pipeline
{

/** A plugin found on disk, with its descriptor already read. */
struct FDiscoveredPlugin
{
	FString Name;
	FString FilePath;
	FPluginDescriptor Descriptor;
};

/** The plugins under BaseDirectory/SubDirectory and under the same SubDirectory of each of its extension directories
 * (Platforms/<Platform>, Restricted/<Folder> and Restricted/<Folder>/Platforms/<Platform>), in the order UAT reads them:
 * the base directory first, then the platform extensions, then the restricted ones, and by path within each. Outside
 * the engine directory, a platform extension counts only when the engine has that platform. A plugin under a
 * .ubtignore is hidden, as it is from UBT. A plugin extension (a descriptor marked as extending another plugin) is
 * part of its parent and is not listed. A second plugin of a name already found is listed too, as UAT lists it.
 * Returns false, having logged why, when a descriptor cannot be read: UAT stops the run there too. */
bool DiscoverPlugins(const FString& BaseDirectory, const FString& SubDirectory, TArray<FDiscoveredPlugin>& OutPlugins);

}
