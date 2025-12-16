// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

#define UE_API FILESANDBOXCORE_API

class FName;

namespace UE::FileSandboxCore
{
/** Handles cleaning up assets that no longer exist. */
UE_API void PurgePackages(const TConstArrayView<FName>& InPackageNames);

/** Reloads packages that were modified */
UE_API bool HotReloadPackages(const TConstArrayView<FName>& InPackageNames);
UE_API bool HotReloadPackages(const TConstArrayView<UPackage*>& InPackages);

/** @return Packages with in-memory changes. */
UE_API TArray<UPackage*> GetDirtyPackages();
/** @return Whether there are packages with in-memory changes. */
inline bool HasDirtyPackages() { return !GetDirtyPackages().IsEmpty(); }
}

#undef UE_API