// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePerception.h"

#include "Perception/AIPerceptionSpatialRegistry.h"
#include "Component.h"
#include "Entity.h"
#include "SimulationEntity.h"
#include "SpatialSenseProxy.h"
#include "VersePerceptionTrace.h"

#define LOCTEXT_NAMESPACE "FVersePerceptionModule"

namespace
{
	/** Resolve a participant to the simulation it belongs to, as an opaque identity. */
	FObjectKey ResolveParticipantSimulation(const UWorld* World, const UObject* Participant)
	{
		if (!World || !Participant)
		{
			return FObjectKey();
		}

		verse::simulation_entity* Sim = nullptr;

		// A proxy resolves through its component's entity ancestry; an actor through the world's lifetime component.
		if (const USpatialSenseProxy* Proxy = Cast<USpatialSenseProxy>(Participant))
		{
			verse::component* Comp = Proxy->GetComponent();
			verse::entity* Entity = Comp ? Comp->GetEntity() : nullptr;
			Sim = Entity ? ASimulationEntity::GetSimulationEntity(Entity) : nullptr;
		}
		else if (const AActor* Actor = Cast<AActor>(Participant))
		{
			Sim = ASimulationEntity::GetSimulationEntity(World, Actor);
		}

		// One fallback for every kind: a null key would silently isolate the row from its whole world.
		return FObjectKey(Sim ? Sim : ASimulationEntity::GetRootSimulationEntity(World));
	}
}

void FVersePerceptionModule::StartupModule()
{
	// The simulation concept lives here, so AIModule takes it by injection at module scope.
	UAIPerceptionSpatialRegistry::SetScopeResolver(
		UAIPerceptionSpatialRegistry::FScopeResolver::CreateStatic(&ResolveParticipantSimulation));

	UE::VersePerception::Trace::Startup();
}

void FVersePerceptionModule::ShutdownModule()
{
	UE::VersePerception::Trace::Shutdown();

	// The bound function unloads with this module, so the registry must not keep a handle to it.
	UAIPerceptionSpatialRegistry::SetScopeResolver(UAIPerceptionSpatialRegistry::FScopeResolver());
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FVersePerceptionModule, VersePerception)
