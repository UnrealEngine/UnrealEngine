// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassAdaptiveNavigationAgents.h"

#if WITH_GAMEPLAY_DEBUGGER

#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassActorSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"

namespace UE::Mass::Debug
{

/** Appends the chunk's entity locations inside WorldBounds, skipping entities whose actor is a pawn. */
static void AppendChunkLocations(FMassExecutionContext& Context, const FBox& WorldBounds, TArray<FVector>& OutLocations)
{
	const TConstArrayView<FTransformFragment> Transforms = Context.GetFragmentView<FTransformFragment>();
	const TConstArrayView<FMassActorFragment> Actors = Context.GetFragmentView<FMassActorFragment>();
	for (int32 EntityIndex = 0; EntityIndex < Transforms.Num(); ++EntityIndex)
	{
		if (Actors.Num() > 0 && Cast<APawn>(Actors[EntityIndex].Get()) != nullptr)
		{
			continue;
		}

		const FVector Location = Transforms[EntityIndex].GetTransform().GetLocation();
		if (WorldBounds.IsInsideXY(Location))
		{
			OutLocations.Add(Location);
		}
	}
}

void GatherMassEntityLocations(const UWorld* World, const FBox& WorldBounds, TArray<FVector>& OutLocations)
{
	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (EntitySubsystem == nullptr)
	{
		return;
	}

	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	FMassExecutionContext ExecutionContext(EntityManager);
	FMassEntityQuery Query(EntityManager.AsShared());
	Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FMassActorFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	Query.ForEachEntityChunk(ExecutionContext, [&WorldBounds, &OutLocations](FMassExecutionContext& Context)
	{
		AppendChunkLocations(Context, WorldBounds, OutLocations);
	});
}

} // namespace UE::Mass::Debug

#endif // WITH_GAMEPLAY_DEBUGGER
