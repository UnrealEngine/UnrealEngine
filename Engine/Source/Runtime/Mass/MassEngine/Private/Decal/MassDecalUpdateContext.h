// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Misc/NotNull.h"
#include "SceneProxies/DeferredDecalProxy.h"
#include "Templates/UnrealTemplate.h"

class FSceneInterface;

/**
 * Batches decal additions and in-place updates into a single FSceneInterface::BatchUpdateDecals call.
 * They are the same payload with a different OperationType, so one context batches both.
 * Removal goes through FMassDestroyRenderStateContext with every other kind's.
 * Bound to its scene at construction.
 */
struct FMassDecalUpdateContext final
{
	UE_NONCOPYABLE(FMassDecalUpdateContext)

	/** Every decal queued through this context must belong to InScene, which receives them all in one BatchUpdateDecals. */
	explicit FMassDecalUpdateContext(TNotNull<FSceneInterface*> InScene);

	/**
	 * Flushes what is still queued.
	 * BatchUpdateDecals is a game-thread call, so the scope must end there too.
	 */
	~FMassDecalUpdateContext();

	TNotNull<FSceneInterface*> GetScene() const
	{
		return Scene;
	}

	/**
	 * Flushes everything queued so far.
	 * Safe to call repeatedly, and the destructor calls it too.
	 */
	void Process();

	/**
	 * Queues one decal add or update, or applies it to InScene right away when InContext is null.
	 * @param InParams fully populated including OperationType and DecalProxy.
	 */
	static void UpdateDecal(FMassDecalUpdateContext* InContext, const FDeferredDecalUpdateParams& InParams, FSceneInterface* InScene);

private:
	TNotNull<FSceneInterface*> Scene;

	TArray<FDeferredDecalUpdateParams> Updates;
};
