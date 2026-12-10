// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/AssertionMacros.h"
#include "Misc/NotNull.h"
#include "Templates/UnrealTemplate.h"

class FSceneInterface;
class FDecalPrimitive;
class FPrimitiveSceneProxy;
struct FPrimitiveProxyRelease;
struct FPrimitiveSceneInfoData;

/*
 * Context to batch the destroy render states of one scene.
 * One batch per proxy kind; the kinds differ only in the scene call that removes a batch (see RemoveBatch).
 * Bound to its scene at construction, so a pass without a scene simply builds no context (see the TOptional call sites).
 * Lights are not here: they reach the renderer through the light state stream, which removes them.
 */
struct FMassDestroyRenderStateContext final
{
public:
	UE_NONCOPYABLE(FMassDestroyRenderStateContext)

	/** Every proxy queued through this context must belong to InScene, which receives them in one removal call per proxy kind. */
	explicit FMassDestroyRenderStateContext(TNotNull<FSceneInterface*> InScene);
	/** Flushes what is still queued. */
	~FMassDestroyRenderStateContext();

	TNotNull<FSceneInterface*> GetScene() const
	{
		return Scene;
	}

	/**
	 * Flushes everything queued so far.
	 * Safe to call repeatedly, and the destructor calls it too; call it explicitly only when later work in the same scope depends on the removals being issued.
	 */
	void Process();

	/**
	 * Queues the primitive's proxy for the batched removal, or removes it from InScene right away when InContext is null. Moves the proxy and
	 * its entity out of the scene data (UE::StateStream::Primitive::MakeProxyRelease): the scene releases the entity with the batch.
	 */
	static void DestroyProxy(FMassDestroyRenderStateContext* InContext, FPrimitiveSceneInfoData& InSceneData, FSceneInterface* InScene);
	/** Queues the decal primitive for the batched removal, or removes it from InScene right away when InContext is null. */
	static void DestroyProxy(FMassDestroyRenderStateContext* InContext, FDecalPrimitive* InDecalPrimitive, FSceneInterface* InScene);

private:
	/** The batch holding entries of TEntry, specialized per kind. */
	template <typename TEntry>
	TArray<TEntry>& GetBatch();

	/** The scene call removing one batch, the only part of the removal that differs per kind. */
	static void RemoveBatch(TNotNull<FSceneInterface*> InScene, TArray<FPrimitiveProxyRelease>&& InEntries);
	static void RemoveBatch(TNotNull<FSceneInterface*> InScene, TArray<FDecalPrimitive*>&& InEntries);

	template <typename TEntry>
	static void DestroyProxyInternal(FMassDestroyRenderStateContext* InContext, TEntry&& InEntry, FSceneInterface* InScene);

	template <typename TEntry>
	void ProcessBatch();

	TNotNull<FSceneInterface*> Scene;
	/** The primitive proxies to remove, each with its entity */
	TArray<FPrimitiveProxyRelease> PrimitiveProxyReleases;
	TArray<FDecalPrimitive*> DecalPrimitives;
};
