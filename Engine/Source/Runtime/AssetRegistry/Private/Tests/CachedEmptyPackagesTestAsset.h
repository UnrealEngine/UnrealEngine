// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#if WITH_TESTS

#include "CachedEmptyPackagesTestAsset.generated.h"

/**
 * The asset the CachedEmptyPackages tests put in a package
 */
UCLASS()
class UCachedEmptyPackagesTestAsset : public UObject
{
	GENERATED_BODY()
};

#endif // WITH_TESTS
