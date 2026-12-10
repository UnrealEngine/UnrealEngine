// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "TimerManager.h"

class UWorld;

/**
 * Lifespan of fading decals: fade, then destroy. Game thread timer logic shared by UDecalComponent and FastGeo decals.
 * The fade itself is evaluated by the renderer from the decal's lifetime fade constants.
 */
namespace UE::Decal::Lifespan
{
	/** Time from spawn until the fade out completes, 0 or less when the decal does not fade out. */
	inline float Get(const float InFadeStartDelay, const float InFadeDuration)
	{
		return InFadeStartDelay + InFadeDuration;
	}

	/** True when the owner is destroyed once the fade completes: bDestroyOwnerAfterFade and an actual fade out. */
	inline bool ShouldDestroyOwnerAfterFade(const bool bInDestroyOwnerAfterFade, const float InFadeStartDelay, const float InFadeDuration)
	{
		return bInDestroyOwnerAfterFade && (InFadeDuration > 0.0f || InFadeStartDelay > 0.0f);
	}

	/**
	 * (Re)starts the lifespan timer: a positive InLifeSpan calls InOnExpired once after InLifeSpan seconds, replacing a
	 * pending timer. Zero or less clears the timer.
	 */
	ENGINE_API void SetTimer(UWorld& InWorld, FTimerHandle& InOutTimerHandle, const float InLifeSpan, FTimerDelegate&& InOnExpired);
}
