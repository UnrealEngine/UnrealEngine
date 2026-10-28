// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphMassWorldSupport.h"

#include "Component.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityWorldHelpers.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Templates/Casts.h"

namespace UE::SceneGraphMass
{
	// Kept out of the API on purpose: SceneGraph does not hand out worlds, and this resolution order exists for the presentation pick alone.
	static const UWorld* ResolveInitializationWorld(const UObject* Object)
	{
		const verse::entity* Entity = Cast<verse::entity>(Object);
		if (const verse::component* Component = Cast<verse::component>(Object))
		{
			Entity = Component->GetEntity();
		}
		if (const UWorld* World = UE::EntityWorldHelpers::GetWorldFromEntity(Entity))
		{
			return World;
		}
		return Object ? Object->GetWorld() : nullptr;
	}

	bool DoesWorldHostMassEntities(const UObject* Object)
	{
		// Queried rather than derived from the world type,
		// so the result also honors mass.RuntimeSubsystemsEnabled and the subsystem creation overrides the tests use.
		// The prefab editor forces the entity subsystem alone into its preview world,
		// and the Mass presentation builds no render state without signals.
		const UWorld* World = ResolveInitializationWorld(Object);
		return World != nullptr
			&& World->GetSubsystem<UMassEntitySubsystem>() != nullptr
			&& World->GetSubsystem<UMassSignalSubsystem>() != nullptr;
	}
} // UE::SceneGraphMass
