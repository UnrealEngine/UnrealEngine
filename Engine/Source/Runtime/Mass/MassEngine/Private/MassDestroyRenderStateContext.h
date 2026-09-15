// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Misc/AssertionMacros.h"
#include "Misc/NotNull.h"
#include "Templates/UnrealTemplate.h"

class FSceneInterface;
class FDeferredDecalProxy;
class FLightSceneProxy;
class FPrimitiveSceneProxy;

/*
 * Context to batch the destroy render states of one scene.
 * One batch per proxy kind; the kinds differ only in the scene call that removes a batch (see RemoveBatch).
 * Bound to its scene at construction like FMassAddLightContext, so a pass without a scene simply builds no context (see the TOptional call sites).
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

	/** Queues the proxy for the batched removal, or removes it from InScene right away when InContext is null. */
	static void DestroyProxy(FMassDestroyRenderStateContext* InContext, FPrimitiveSceneProxy* InPrimitiveSceneProxy, FSceneInterface* InScene);
	static void DestroyProxy(FMassDestroyRenderStateContext* InContext, FDeferredDecalProxy* InDeferredDecalProxy, FSceneInterface* InScene);
	/**
	 * Takes the proxy alone: FSceneInterface::BatchRemoveLights reads nothing else from the FLightSceneDesc entries it is handed.
	 * The descs are built at removal time.
	 */
	static void DestroyProxy(FMassDestroyRenderStateContext* InContext, FLightSceneProxy* InLightSceneProxy, FSceneInterface* InScene);

private:
	/** The batch holding proxies of TProxy, specialized per kind. */
	template <typename TProxy>
	TArray<TProxy*>& GetBatch();

	/** The scene call removing one batch of TProxy, the only part of the removal that differs per kind. */
	static void RemoveBatch(TNotNull<FSceneInterface*> InScene, TArray<FPrimitiveSceneProxy*>&& InProxies);
	static void RemoveBatch(TNotNull<FSceneInterface*> InScene, TArray<FDeferredDecalProxy*>&& InProxies);
	static void RemoveBatch(TNotNull<FSceneInterface*> InScene, TArray<FLightSceneProxy*>&& InProxies);

	template <typename TProxy>
	static void DestroyProxyInternal(FMassDestroyRenderStateContext* InContext, TProxy* InProxy, FSceneInterface* InScene);

	template <typename TProxy>
	void ProcessBatch();

	TNotNull<FSceneInterface*> Scene;
	TArray<FPrimitiveSceneProxy*> PrimitiveSceneProxies;
	TArray<FDeferredDecalProxy*> DeferredDecalProxies;
	TArray<FLightSceneProxy*> LightSceneProxies;
};
