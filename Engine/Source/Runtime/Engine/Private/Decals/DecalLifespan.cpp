// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decals/DecalLifespan.h"

#include "Engine/World.h"

namespace UE::Decal::Lifespan
{
	void SetTimer(UWorld& InWorld, FTimerHandle& InOutTimerHandle, const float InLifeSpan, FTimerDelegate&& InOnExpired)
	{
		check(IsInGameThread());
		FTimerManager& TimerManager = InWorld.GetTimerManager();
		if (InLifeSpan <= 0.0f)
		{
			TimerManager.ClearTimer(InOutTimerHandle);
			return;
		}

		TimerManager.SetTimer(InOutTimerHandle, MoveTemp(InOnExpired), InLifeSpan, false);
	}
}
