// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

class FName;

namespace UE::FileSandboxCore
{
/** Handles cleaning up assets that no longer exist. */
void PurgePackages(const TArray<FName>& InPackageNames);

/** Reloads packages that were modified */
void HotReloadPackages(const TArray<FName>& InPackageNames);
}
