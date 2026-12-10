// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrimitiveSceneInfoData.h"
#include "Containers/Ticker.h"
#include "GameFramework/Actor.h"

/** Next id to be used by a component. */
// 0 is reserved to mean invalid
FThreadSafeCounter FPrimitiveSceneInfoData::NextPrimitiveId;

void FPrimitiveSceneInfoData::ReleaseHitProxies()
{
#if WITH_EDITOR
	if (HitProxies.IsEmpty())
	{
		return;
	}

	if (IsInGameThread())
	{
		HitProxies.Empty();
		return;
	}

	ExecuteOnGameThread(UE_SOURCE_LOCATION, [HitProxiesToRelease = MoveTemp(HitProxies)]() mutable
	{
		HitProxiesToRelease.Empty();
	});
	HitProxies.Empty();
#endif
}

void FPrimitiveSceneInfoData::SetLastRenderTime(float InLastRenderTime, bool bUpdateLastRenderTimeOnScreen) const
{
	SetLastRenderTime(InLastRenderTime);

	if (bUpdateLastRenderTimeOnScreen)
	{
		SetLastRenderTimeOnScreen(InLastRenderTime);
	}

	if (OwnerLastRenderTimePtr)
	{
		OwnerLastRenderTimePtr->SetLastRenderTime(InLastRenderTime);
	}
}