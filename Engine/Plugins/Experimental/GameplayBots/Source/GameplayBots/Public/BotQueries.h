// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"

class AActor;
class UWorld;

namespace GameplayBots
{
	/** Nearest to From (any order when From is null). MaxDistance 0 = unlimited. */
	GAMEPLAYBOTS_API AActor* FindNearestActor(const UWorld* World, TSubclassOf<AActor> ActorClass, const AActor* From, float MaxDistance, TFunctionRef<bool(const AActor&)> Filter = [](const AActor&) { return true; });

	GAMEPLAYBOTS_API bool HasLineOfSight(const AActor* From, const AActor* To);
}
