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
	 * A world with the entity manager alone, such as the prefab editor preview world,
	 * holds Mass entities that nothing presents, so it does not count.
	 * The world is resolved through the entity, its parents and outers, since a level-loaded entity initializes before AddedToScene assigns its world.
	 */
	UE_API bool DoesWorldHostMassEntities(const UObject* Object);
} // UE::SceneGraphMass

#undef UE_API
