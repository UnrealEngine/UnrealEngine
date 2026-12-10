// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "SceneProxies/DecalSceneProxy.h"
#include "Templates/UnrealTemplate.h"

class FDecalPrimitive;
class FSceneInterface;

/** One in-place update of the single-instance decal primitive of a Mass decal. */
struct FMassDecalUpdate
{
	FDecalPrimitive* Primitive = nullptr;
	/** The decal transform, including the decal size. */
	FTransform TransformWithDecalScale;
	/** The new values of the decal (color, fade screen size, lifetime fade), unset when only the transform changed. */
	TOptional<FDecalInstance> Values;
};

/**
 * Batches the in-place updates of decal primitives: their moves go to the scene as one transform update.
 * Removal goes through FMassDestroyRenderStateContext with every other kind's.
 * Bound to its scene at construction.
 */
struct FMassDecalUpdateContext final
{
	UE_NONCOPYABLE(FMassDecalUpdateContext)

	/**
	 * Every decal queued through this context must belong to InScene.
	 * The moves reach it as one transform update, each value update is one scene call per decal.
	 */
	explicit FMassDecalUpdateContext(TNotNull<FSceneInterface*> InScene);

	/**
	 * Flushes what is still queued.
	 * The scene calls are game-thread calls, so the scope must end there too.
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

	/** Queues one in-place decal update, or applies it to InScene right away when InContext is null. */
	static void UpdateDecal(FMassDecalUpdateContext* InContext, const FMassDecalUpdate& InUpdate, FSceneInterface* InScene);

private:
	TNotNull<FSceneInterface*> Scene;

	TArray<FMassDecalUpdate> Updates;
};
