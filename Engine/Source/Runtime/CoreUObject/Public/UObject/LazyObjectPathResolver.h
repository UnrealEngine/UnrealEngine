// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Misc/Guid.h"
#include "UObject/SoftObjectPath.h"

COREUOBJECT_API DECLARE_LOG_CATEGORY_EXTERN(LogLazyObjectPath, Log, All);

/**
 * Resolves save-time TLazyObjectPtr GUIDs to FSoftObjectPath using a precomputed
 * mapping produced by the LazyObjectGuidMapCommandlet. 
 * This lets PostLoad/PostSerialize migrate persistent data from TLazyObjectPtr 
 * to TSoftObjectPtr without requiring the referenced object to be loaded.
 */
struct FLazyObjectPathResolver
{
	/** Loads <Project>/Config/LazyObjectGuidMap.ini if present. */
	static COREUOBJECT_API void Initialize();

	/** Returns true if a mapping exists for InGuid; OutPath set to the mapped path. Logs a warning
	 *  when a valid GUID cannot be resolved (no mapping installed, or GUID absent from the mapping). */
	static COREUOBJECT_API bool TryResolve(const FGuid& InGuid, FSoftObjectPath& OutPath);

private:
	FLazyObjectPathResolver() = delete;
};
