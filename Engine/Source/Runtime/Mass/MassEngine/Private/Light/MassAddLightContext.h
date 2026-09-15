// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Misc/NotNull.h"
#include "Templates/UnrealTemplate.h"

class FSceneInterface;
struct FLightSceneDesc;

/**
 * Batches light additions into a single FSceneInterface::BatchAddLights call.
 *
 * Bound to its scene at construction, like FMassDestroyRenderStateContext on the remove side.
 */
struct FMassAddLightContext final
{
public:
	UE_NONCOPYABLE(FMassAddLightContext)

	/** Every light added through this context must belong to InScene, which receives them all in one BatchAddLights. */
	explicit FMassAddLightContext(TNotNull<FSceneInterface*> InScene);
	/** Flushes what is still queued; BatchAddLights is a game-thread call, so the scope must end there too. */
	~FMassAddLightContext();

	TNotNull<FSceneInterface*> GetScene() const
	{
		return Scene;
	}

	/**
	 * Flushes everything queued so far.
	 * Safe to call repeatedly, and the destructor calls it too.
	 */
	void Process();

	/** Grows the pending batch for InNum more lights, so a chunk-sized pass adds without reallocating. */
	void Reserve(int32 InNum);

	/**
	 * Queues one light of this context's scene for the batched addition.
	 * @param InLightSceneDesc pairs the proxy with the transform the renderer will stamp onto it.
	 *   BatchAddLights is the only place a light's transform is consumed, so it must be correct here.
	 */
	void Add(FLightSceneDesc&& InLightSceneDesc);

private:
	TNotNull<FSceneInterface*> Scene;
	TArray<FLightSceneDesc> Lights;
};

