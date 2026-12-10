// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#if WITH_TESTS

#include "PackageMigration_CachedEmptyPackagesTestAsset.generated.h"

/**
 * The asset the PackageMigration CachedEmptyPackages tests put in a package
 */
UCLASS()
class UPackageMigration_CachedEmptyPackagesTestAsset : public UObject
{
	GENERATED_BODY()
};

#endif // WITH_TESTS
