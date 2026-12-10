// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

#if USE_USD_SDK && DO_USD_CACHING

class UDeformableComponent;
struct FObservedComponent;

namespace UE::Chaos::Deformable
{
	// Returns the absolute on-disk directory for a deformable component's USD sim cache.
	CHAOSDEFORMABLEENGINE_API FString GetUSDCacheDirectory(const FObservedComponent& InObserved);

	// Returns the USD cache file name (without extension) for a deformable component.
	CHAOSDEFORMABLEENGINE_API FString GetUSDCacheFileName(const UDeformableComponent* DeformableComponent);

	// Returns the full read path to a deformable component's USD sim cache file.
	CHAOSDEFORMABLEENGINE_API FString GetUSDCacheFilePathRO(const FObservedComponent& InObserved, const UDeformableComponent* DeformableComponent);
}

#endif // USE_USD_SDK && DO_USD_CACHING
