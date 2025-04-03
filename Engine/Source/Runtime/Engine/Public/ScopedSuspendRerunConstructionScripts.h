// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#if WITH_EDITOR

class ENGINE_API FScopedSuspendRerunConstructionScripts
{
public:
    FScopedSuspendRerunConstructionScripts();
    ~FScopedSuspendRerunConstructionScripts();

    // Called by AActor::RerunConstructionScripts() to see if it's suspended
    static bool IsSuspended()
    {
        return SuspensionCount > 0;
    }

    // Queues an actor for a deferred rerun
    static void DeferRerun(AActor* Actor);

private:
    // How many nested scopes are active
    static int32 SuspensionCount;

    // All actors that attempted to rerun while suspended
    static TSet<TWeakObjectPtr<AActor>> PendingActors;
};

#endif