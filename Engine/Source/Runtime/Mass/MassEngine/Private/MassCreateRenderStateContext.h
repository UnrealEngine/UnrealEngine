// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "Decal/MassDecalUpdateContext.h"
#include "Misc/Optional.h"
#include "Templates/UnrealTemplate.h"

class FSceneInterface;
class UWorld;
struct FMassEntityManager;

/**
 * Batches the scene additions of one create pass, whatever kind of render state they come from.
 * Primitives go through FRegisterComponentContext. Decals add their primitive directly and only take the scene from FMassDecalUpdateContext.
 * Lights reach the renderer through the light state stream and add nothing here.
 * Each batch is created on first use.
 * The mirror of FMassDestroyRenderStateContext, which batches the removals of every kind the same way.
 * Bound to the entity manager's world and scene at construction.
 * A pass in a world without a scene still runs.
 * The renderer batches additions per proxy kind, so a kind with a batch API of its own adds its arm here rather than through the binding table.
 */
struct FMassCreateRenderStateContext final
{
public:
	UE_NONCOPYABLE(FMassCreateRenderStateContext)

	explicit FMassCreateRenderStateContext(const FMassEntityManager& EntityManager);

	/**
	 * Flushes what is still queued.
	 * Every batch issues game-thread scene calls, so the scope must end there too.
	 */
	~FMassCreateRenderStateContext();

	/** The scene the pass adds to, or null in a world without one. */
	FSceneInterface* GetScene() const
	{
		return Scene;
	}

	/** The primitive registration batch, initialized with the world on first use. */
	FRegisterComponentContext& GetPrimitiveContext();

	/** The decal context, which gives decals their scene, or null in a world without a scene, where no decal gets a primitive. */
	FMassDecalUpdateContext* GetDecalContext();

	/** Whether any primitive went through GetPrimitiveContext, so the create pass knows the editor hit-proxy map needs a redraw. */
	bool HasPrimitiveContext() const
	{
		return PrimitiveContext.IsInitialized();
	}

	/**
	 * Flushes everything queued so far.
	 * Safe to call repeatedly, and the destructor calls it too.
	 */
	void Process();

private:
	UWorld* World = nullptr;
	FSceneInterface* Scene = nullptr;
	FRegisterComponentContext PrimitiveContext;
	TOptional<FMassDecalUpdateContext> DecalContext;
};
