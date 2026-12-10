// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "UObject/NameTypes.h"
#include "WorldPartition/WorldPartitionHandle.h"

class UPackage;

class FWorldPartitionPackageHelper
{
public:
	static void UnloadPackage(UPackage* InPackage);

	/**
	 * Destroys a loaded external actor and everything tied to its actor package: removes its actor descriptor,
	 * trashes the other objects found in the package so it can be reused by a subsequent creation of the same actor,
	 * and leaves a UDeletedObjectPlaceholder behind so the save flow deletes the actor file from disk.
	 * Loads the actor first when the handle is unloaded.
	 * @return true if the actor descriptor was removed and the actor destroyed.
	 */
	static bool DeleteLoadedExternalActor(const FWorldPartitionHandle& InActorHandle);
};

#endif