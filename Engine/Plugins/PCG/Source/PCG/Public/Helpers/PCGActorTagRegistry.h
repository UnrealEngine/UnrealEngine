// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"

class AActor;

// Appends the tags an actor carries outside of AActor::Tags. Called on any thread, under the same guarantees as PCG::GetActorTags.
DECLARE_DELEGATE_TwoParams(FPCGAppendActorTags, const AActor& /*InActor*/, TArray<FName>& /*InOutTags*/);

/** Providers of the extra actor tags returned by PCG::GetActorTags. Consulted from worker threads, so providers are registered on module startup. */
class FPCGActorTagRegistry
{
public:
	PCG_API void RegisterActorTagProvider(const FGuid& InID, FPCGAppendActorTags InProvider);
	PCG_API void UnregisterActorTagProvider(const FGuid& InID);

	PCG_API void AppendActorTags(const AActor& InActor, TArray<FName>& InOutTags) const;

private:
	TMap<FGuid, FPCGAppendActorTags> ActorTagProviders;
};
