// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class UObject;

#define UE_API COMPONENT_API

namespace UE::SceneGraphMass
{
	/**
	 * True when the world a SceneGraph component or entity initializes in
	 * hosts a Mass entity manager and the Mass signal subsystem.
	 * Queried from the world's subsystems rather than its type, so a world type that gains Mass needs no change here.
	 * A world with the entity manager alone holds Mass entities that nothing presents, so it does not count.
	 * The world is resolved through the entity, its parents and outers, since a level-loaded entity initializes before AddedToScene assigns its world.
	 * Every component with a Mass presentation asks this before picking it, and keeps its non-Mass implementation when the answer is no.
	 */
	UE_API bool DoesWorldHostMassEntities(const UObject* Object);

	/**
	 * True when the world hosts Mass entities (DoesWorldHostMassEntities) and the Mass simulation subsystem, which owns the processing phases.
	 * In editor builds an editor preview world hosts the Mass core without it, and presents from the end-of-frame pass alone.
	 * A component whose Mass path is completed by a phase processor asks this one.
	 * It does not tell whether the phases are running, which mass.SimulationTickingEnabled decides in a game world.
	 */
	UE_API bool DoesWorldHostMassSimulation(const UObject* Object);
} // UE::SceneGraphMass

#undef UE_API
