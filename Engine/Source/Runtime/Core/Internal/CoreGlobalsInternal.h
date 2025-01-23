// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "Misc/Build.h"

#if WITH_EDITOR
extern CORE_API bool PRIVATE_GIsRunningHybridCookedEditor;
#endif

/**
 * Check if the editor is running in Hybrid Cooked Editor mode (where it can dynamically choose between cooked assets and uncooked files
 */
FORCEINLINE bool IsRunningHybridCookedEditor()
{
#if WITH_EDITOR
	return PRIVATE_GIsRunningHybridCookedEditor;
#else
	return false;
#endif
}
