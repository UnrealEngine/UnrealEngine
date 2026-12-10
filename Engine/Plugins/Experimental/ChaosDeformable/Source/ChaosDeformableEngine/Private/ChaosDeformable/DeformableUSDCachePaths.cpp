// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableUSDCachePaths.h"

#if USE_USD_SDK && DO_USD_CACHING

#include "Chaos/CacheManagerActor.h"
#include "ChaosCachingUSD/CacheAdapterHelpers.h"
#include "ChaosDeformable/DeformableComponent.h"

namespace UE::Chaos::Deformable
{
	FString GetUSDCacheDirectory(const FObservedComponent& InObserved)
	{
		return UE::ChaosCachingUSD::GetUSDCacheDirectory(InObserved.USDCacheDirectory.Path);
	}

	FString GetUSDCacheFileName(const UDeformableComponent* DeformableComponent)
	{
		return UE::ChaosCachingUSD::GetUSDCacheFileName(DeformableComponent, TEXT("DeformableCache"));
	}

	FString GetUSDCacheFilePathRO(const FObservedComponent& InObserved, const UDeformableComponent* DeformableComponent)
	{
		return UE::ChaosCachingUSD::GetUSDCacheFilePathRO(GetUSDCacheDirectory(InObserved), DeformableComponent, TEXT("DeformableCache"), UE::ChaosCachingUSD::GetCacheWriteBinaryUSD());
	}
}

#endif // USE_USD_SDK && DO_USD_CACHING
