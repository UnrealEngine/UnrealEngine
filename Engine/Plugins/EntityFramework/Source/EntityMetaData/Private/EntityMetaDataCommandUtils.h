// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Entity metadata functions of the EntityMetaData module that its console commands and console variables share, and that its tests and dev
 * tools use: not part of the module's public API.
 */

#include "Containers/UnrealString.h"
#include "Misc/Paths.h"

class UWorld;

namespace UE::EntityMetaData::Private
{

/**
 * InFilename as an absolute path in the platform's form (FPaths::ConvertRelativePathToFull, then FPaths::MakePlatformFilename: backslashes on
 * Windows).
 *
 * This is because the commands log the files they write in this form, so that a logged path can be pasted into a file browser as it is.
 *
 * An empty InFilename stays empty.
 *
 * Example, on Windows with the engine binaries in F:\p4\FNMain\Engine\Binaries\Win64:
 *   - "../../../FortniteGame/Saved/Gym_Map.txt" -> "F:\p4\FNMain\FortniteGame\Saved\Gym_Map.txt".
 */
inline FString MakePlatformFullPath(const FString& InFilename)
{
	if (InFilename.IsEmpty())
	{
		return InFilename;
	}
	FString FullPath = FPaths::ConvertRelativePathToFull(InFilename);
	FPaths::MakePlatformFilename(FullPath);
	return FullPath;
}

/** The hint every command gives when it finds no world metadata because the read side is off. */
void LogNoWorldMetaData(const UWorld* InWorld);

/**
 * Creates or removes the entity metadata subsystems so that they match SceneGraph.EntityMetaData.Enabled.
 *
 * Called when SceneGraph.EntityMetaData.Enabled was set. The console cannot set it (read only): this serves the tests, which switch it from
 * code around each test (OnEnabledChanged, EntityMetaDataEnabledForTests.h).
 *
 * Results:
 *   - IsEnabled no longer matches whether the subsystems exist: creates or removes UEntityClassMetaData and the UEntityWorldMetaData of the
 *     editor worlds, around the OnEnabledChanged broadcast; a turn-on that a listener of a tree built during it turned off again broadcasts
 *     no true (that turn-off broadcast false);
 *   - they already match: nothing.
 *
 * It handles these cases:
 *   - before the editor exists (a value from an ini, read at startup): nothing; the subsystems are then created with the editor and its worlds;
 *   - set while the metadata is in use (a reader holding metadata pointers): deferred until nothing reads the metadata;
 *   - set from inside a change of a world store or a package change notification (UEntityWorldMetaData::IsStoreChanging,
 *     UEntityClassMetaData::IsNotifyingPackageChanges): refused with an ensure, nothing changed.
 */
void ApplyEntityMetaDataEnabledChange();

} // namespace UE::EntityMetaData::Private
