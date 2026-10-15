// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PCGActorTagRegistry.h"

void FPCGActorTagRegistry::RegisterActorTagProvider(const FGuid& InID, FPCGAppendActorTags InProvider)
{
	check(!ActorTagProviders.Contains(InID));
	ActorTagProviders.Add(InID, MoveTemp(InProvider));
}

void FPCGActorTagRegistry::UnregisterActorTagProvider(const FGuid& InID)
{
	ActorTagProviders.Remove(InID);
}

void FPCGActorTagRegistry::AppendActorTags(const AActor& InActor, TArray<FName>& InOutTags) const
{
	for (const TPair<FGuid, FPCGAppendActorTags>& Provider : ActorTagProviders)
	{
		Provider.Value.ExecuteIfBound(InActor, InOutTags);
	}
}
