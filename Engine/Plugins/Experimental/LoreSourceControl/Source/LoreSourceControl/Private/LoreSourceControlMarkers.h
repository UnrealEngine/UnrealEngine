// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

namespace LoreSourceControlMarkers
{

/** Stores the revision (id or branch@id) of the repository at the root outside the data directory, so it can be restored if the data directory is lost */
void Save(const FString& InRepositoryRoot, const FString& InRepositoryId, const FString& InRevision);

/** Loads the revision last stored for the repository at the root, returns false if there is no valid marker */
bool Load(const FString& InRepositoryRoot, const FString& InRepositoryId, FString& OutRevision);

}
