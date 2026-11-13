// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphMassWorldSupport.h"

#include "Component.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityWorldHelpers.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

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

	static bool HostsMassEntities(const UWorld& World)
	{
		// Queried rather than derived from the world type, so the result also honors mass.RuntimeSubsystemsEnabled.
		// The Mass presentation builds no render state without signals, so an entity manager alone does not qualify.
		return World.HasSubsystem<UMassEntitySubsystem>() && World.HasSubsystem<UMassSignalSubsystem>();
	}

	static bool HostsMassSimulation(const UWorld& World)
	{
		// UMassSimulationSubsystem belongs to a plugin module this one does not depend on, so its class resolves by path.
		static TWeakObjectPtr<UClass> SimulationSubsystemClass;
		UClass* Class = SimulationSubsystemClass.Get();
		if (Class == nullptr)
		{
			Class = FindObject<UClass>(nullptr, TEXT("/Script/MassSimulation.MassSimulationSubsystem"));
			SimulationSubsystemClass = Class;
		}
		return Class != nullptr && World.GetSubsystemBase(Class) != nullptr;
	}

	bool DoesWorldHostMassEntities(const UObject* Object)
	{
		const UWorld* World = ResolveInitializationWorld(Object);
		return World != nullptr && HostsMassEntities(*World);
	}

	bool DoesWorldHostMassSimulation(const UObject* Object)
	{
		const UWorld* World = ResolveInitializationWorld(Object);
		return World != nullptr && HostsMassEntities(*World) && HostsMassSimulation(*World);
	}
} // UE::SceneGraphMass
