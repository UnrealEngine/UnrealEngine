// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphMassWorldSupport.h"

#include "Component.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "EntityWorldHelpers.h"
#include "Mass/TestableEnsures.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "MassSubsystemBase.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::SceneGraphMass
{
	static const verse::entity* ResolveEntity(const UObject* Object)
	{
		if (const verse::component* Component = Cast<verse::component>(Object))
		{
			return Component->GetEntity();
		}
		return Cast<verse::entity>(Object);
	}

	// A root entity (a simulation or level entity) gets no Mass entity in any world, so nothing on it can present through Mass.
	// EnsureMassEntityCreatedInternal in EntityMassHelper.cpp is where a root entity is skipped, and this answer has to follow it.
	static bool IsOnRootEntity(const UObject* Object)
	{
		const verse::entity* Entity = ResolveEntity(Object);
		return Entity != nullptr && Entity->IsRootEntity();
	}

	// Kept out of the API on purpose: SceneGraph does not hand out worlds, and this resolution order exists for the presentation pick alone.
	static const UWorld* ResolveInitializationWorld(const UObject* Object)
	{
		if (const UWorld* World = UE::EntityWorldHelpers::GetWorldFromEntity(ResolveEntity(Object)))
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
		if (IsOnRootEntity(Object))
		{
			return false;
		}
		const UWorld* World = ResolveInitializationWorld(Object);
		// A pick sticks, so the core of a world that waits for a request has to be requested before the first pick.
		const bool bIsPickBeforeRequest = UMassSubsystemBase::IsCoreAwaitingRequest(World) && UE::SceneGraphAPI::Mass::IsMassEnabled();
		testableEnsureMsgf(!bIsPickBeforeRequest, "%hs: %ls picks its presentation in world %ls before anything requested the world's Mass core"
			, __FUNCTION__, *GetNameSafe(Object), *GetNameSafe(World));
		return World != nullptr && HostsMassEntities(*World);
	}

	bool DoesWorldHostMassSimulation(const UObject* Object)
	{
		if (IsOnRootEntity(Object))
		{
			return false;
		}
		const UWorld* World = ResolveInitializationWorld(Object);
		return World != nullptr && HostsMassEntities(*World) && HostsMassSimulation(*World);
	}
} // UE::SceneGraphMass
