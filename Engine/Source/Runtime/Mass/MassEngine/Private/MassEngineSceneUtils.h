// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/World.h"
#include "Mass/EntityManager.h"

class FSceneInterface;

namespace UE::MassEngine
{
	/**
	 * The scene every render state pass of this entity manager adds to and removes from, or null for a world without one.
	 * Derived from the manager rather than from a processor's world so the create and destroy sides can never disagree.
	 */
	inline FSceneInterface* GetScene(const FMassEntityManager& EntityManager)
	{
		const UWorld* World = EntityManager.GetWorld();
		return World ? World->Scene : nullptr;
	}
}
