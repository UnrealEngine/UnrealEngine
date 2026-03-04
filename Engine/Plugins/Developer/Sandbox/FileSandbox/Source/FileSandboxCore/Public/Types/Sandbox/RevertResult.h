// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "UObject/NameTypes.h"

namespace UE::FileSandboxCore
{
/** Result of reverting a sandbox. */
struct UE_EXPERIMENTAL(5.8, "Reverting of single files does not yet work for all cases. See UE-368478.") FRevertResult
{
	/**
	 * The package names that should be hot reloaded.
	 * You must call HotReloadPackages on them.
	 */
	TArray<FName> PackagesPendingHotReload;
	
	/**
	 * The package names that should be purged.
	 * You must call PurgePackages on them.
	 */
	TArray<FName> PackagesPendingPurge;
};
}
