// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "LightSceneDesc.h"
#include "MassDestroyRenderStateContext.h"
#include "Misc/Optional.h"
#include "Templates/UnrealTemplate.h"

class FSceneInterface;
struct FMassEntityManager;

/**
 * Batches what one SignalEntities call of the dirty pass (the entities of one signalled archetype) pushes to the scene:
 * the removals of proxies being rebuilt, and the in-place light updates.
 * A primitive's in-place transform update goes to the scene directly; the light updates and every kind's rebuild removals queue here,
 * so a batch over many kinds still issues one scene call per update type.
 * Bound to the entity manager's scene at construction.
 * Without a scene nothing can be queued, and the removal batch is absent.
 * Like the create context, a kind with in-place scene updates of its own
 * adds its arm here rather than through the binding table.
 */
struct FMassUpdateRenderStateContext final
{
public:
	UE_NONCOPYABLE(FMassUpdateRenderStateContext)

	explicit FMassUpdateRenderStateContext(const FMassEntityManager& EntityManager);
	/** Flushes what is still queued on the game thread the pass runs on. */
	~FMassUpdateRenderStateContext();

	/** The scene the pass updates, or null in a world without one. */
	FSceneInterface* GetScene() const
	{
		return Scene;
	}

	/** The removal batch for the proxies a rebuild drops, or null in a world without a scene, where no proxy exists to drop. */
	FMassDestroyRenderStateContext* GetDestroyContext()
	{
		return DestroyContext.GetPtrOrNull();
	}

	/**
	 * Queues a light transform the live proxy takes in place.
	 * One FSceneInterface::BatchUpdateLightTransforms call per batch.
	 */
	void AddLightTransformUpdate(FLightSceneDesc&& InUpdate);

	/**
	 * Queues a light colour update the live proxy takes in place.
	 * One FSceneInterface::BatchUpdateLightColors call per batch.
	 */
	void AddLightColorUpdate(FLightSceneColorDesc&& InUpdate);

	/**
	 * Flushes everything queued so far.
	 * Safe to call repeatedly, and the destructor calls it too.
	 */
	void Process();

private:
	FSceneInterface* Scene = nullptr;
	TOptional<FMassDestroyRenderStateContext> DestroyContext;
	TArray<FLightSceneDesc> LightTransformUpdates;
	TArray<FLightSceneColorDesc> LightColorUpdates;
};
