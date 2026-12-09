// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "UObject/Object.h"
#include "NavigationDirtyStatsTestSource.generated.h"

/** Supplies actor-owned navigation metadata without component base-navigation membership. */
UCLASS(Transient)
class UNavigationDirtyStatsTestSource : public UObject
{
	GENERATED_BODY()

public:
	virtual UWorld* GetWorld() const override
	{
		const AActor* const Actor = GetTypedOuter<AActor>();

		return Actor ? Actor->GetWorld() : nullptr;
	}
};
