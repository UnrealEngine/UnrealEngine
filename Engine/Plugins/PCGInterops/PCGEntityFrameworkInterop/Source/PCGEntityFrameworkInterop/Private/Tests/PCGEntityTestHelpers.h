// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Engine/EngineTypes.h"
#include "UObject/OverriddenPropertySet.h"

class UPCGComponent;
class UWorld;

namespace verse
{
	class entity;
}

namespace PCGEntityTestHelpers
{
	/** A throwaway world with its own world context, so that destroying it can destroy its actors. Release it with DestroyTestWorld. */
	UWorld* CreateTestWorld(EWorldType::Type WorldType);

	/** Destroys a world made by CreateTestWorld, along with its world context, and nulls InOutWorld. Does nothing on a null world. */
	void DestroyTestWorld(UWorld*& InOutWorld);

	/** A PCG component on an actor in World, to execute a node from in place of the one FTestData puts in the editor's open map. */
	UPCGComponent* CreateExecutionSource(UWorld& World);

	/**
	 * Override operation recorded for Child at its index in Owner's owned-entities array, mirroring the property path
	 * SendOwnedEntitiesAddedEvent raises. None if Child is not currently owned.
	 */
	EOverriddenPropertyOperation OwnedEntityOverrideOperation(verse::entity* Owner, verse::entity* Child);
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
