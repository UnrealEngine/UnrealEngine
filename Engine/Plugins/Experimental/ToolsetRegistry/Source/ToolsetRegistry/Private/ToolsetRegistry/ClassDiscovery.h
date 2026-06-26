// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UClass;

namespace UE::ToolsetRegistry
{
	// Returns soft paths for every UClass derived from BaseClass, sourced from the
	// Asset Registry. Skeleton classes (SKEL_-prefixed) are filtered out.
	// Returns empty when BaseClass is null.
	TOOLSETREGISTRY_API TArray<FSoftClassPath> GetDerivedClasses(UClass* BaseClass);
}
