// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Queue.h"
#include "Mass/EntityHandle.h"

namespace UE::Mass::Utils
{
	/** 
	 * Creates a TArray of entities based on the given EntitiesQueue. Note that it's the caller's responsibility to 
	 * ensure EntitiesCount > 0, otherwise the function will fail a check (with explosive results).
	 */
	MASSCOMMON_API TArray<FMassEntityHandle> EntityQueueToArray(TQueue<FMassEntityHandle, EQueueMode::Mpsc>& EntitiesQueue, const int32 EntitiesCount);

#if !UE_BUILD_SHIPPING

	/**
	 * If this is true, then the mass systems should strive to be as deterministic as possible, this will also enable the fixed random seed
	 * Currently maps to FApp::bUseFixedSeed
	 */
	MASSCOMMON_API bool IsDeterministic();

	/**
	 * If IsDeterministic() returns true, then this function will return the value of mass.RandomSeedOverride in place of InSeed
	 */
	MASSCOMMON_API int32 OverrideRandomSeedForTesting(int32 InSeed);

	/**
	 * If IsDeterministic() returns true, then this function will return the value of mass.RandomSeedOverride in place of FMath::Rand()
	 */
	MASSCOMMON_API int32 GenerateRandomSeed();

#else

	inline constexpr bool IsDeterministic() { return false; }

	inline int32 OverrideRandomSeedForTesting(int32 InSeed) { return InSeed; }

	inline int32 GenerateRandomSeed() { return FMath::Rand(); }
#endif

} // namespace UE::Mass::Utils