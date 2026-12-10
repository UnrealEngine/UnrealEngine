// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/World.h"
#include "Mass/EntityManager.h"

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

	/**
	 * Whether UWorld::PurgeScene has swapped the world's scene for a placeholder for the duration of PIE (r.PurgeEditorSceneDuringPIE).
	 * The placeholder has no render scene and drops every proxy it is handed.
	 */
	inline bool IsScenePurged(const UWorld* World)
	{
#if WITH_EDITOR
		return World != nullptr && World->bPurgedScene;
#else
		return false;
#endif // WITH_EDITOR
	}
}
