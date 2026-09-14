// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/** Compiles the detection of scene proxies that bake a material instance fallback proxy without a dependency scope (see FScene::AddPrimitive). Build-configuration only: it changes the layout of FPrimitiveSceneProxy, so it must not be overridden per module. */
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
	#define UE_TEST_MATERIAL_PROXY_ELISION 0
#else
	#define UE_TEST_MATERIAL_PROXY_ELISION 1
#endif

class FPrimitiveSceneInfo;
class FSceneInterface;
class IPrimitiveComponent;

namespace UE::MaterialInstance
{

/**
 * Identifies who is currently baking material render proxy pointers into cached render state, so that
 * UMaterialInstance::GetRenderProxy() can register the dependent when handing out a fallback proxy.
 * Empty outside the baking scopes: per-frame dynamic fetches re-resolve every frame and pay nothing.
 */
struct FRenderProxyDependencyContext
{
	/** Scene-proxy construction (around IPrimitiveComponent::CreateSceneProxy): constructor-time bakes register per component. */
	const IPrimitiveComponent* ConstructingComponent = nullptr;

	/** Static-mesh bake (DrawStaticElements, parallel rendering thread): bakes register per primitive on the scene. */
	FSceneInterface* BakingScene = nullptr;
	FPrimitiveSceneInfo* BakingPrimitive = nullptr;

	/** Untrackable bake (light functions, owner-constructed scene proxies): a proxy-less instance materializes instead of handing out a fallback that could go stale. */
	bool bForceMaterialize = false;
};

/** Tag selecting the force-materialize scope; mirrors EForceInit. */
enum EForceMaterializeRenderProxies { ForceMaterializeRenderProxies };

#if UE_TEST_MATERIAL_PROXY_ELISION
/** Per-thread count of fallback proxies handed out with no dependency context; owner-constructed scene proxies compare it across their construction to detect untracked bakes. */
ENGINE_API uint32 GetUntrackedFallbackRenderProxyFetchCount();
#endif

/**
 * Threading contract for fallback-proxy dependents
 *
 * A bake registers a dependent after fetching a null proxy, then re-reads the proxy while holding the lock on the dependent map
 * (the component-side map in MaterialInstance.cpp, or FScene::MaterialFallbackDependents). Materialization publishes the proxy with
 * a CAS and only then takes the same lock to consume the entries, so a null re-read guarantees the entry will still be consumed,
 * while a non-null re-read means the consumption may already have happened and the bake queues its own refresh instead.
 *
 * The per-instance flags (bProvidedFallbackRenderProxy, bRegisteredSceneFallbackDependency) are stored before that re-read and
 * loaded after publication or destruction, with a seq_cst fence between the store and the loads, so one side always observes the other.
 *
 * RF_BeginDestroyed is checked under the same locks, so a registration racing BeginDestroy's purge either is purged or skips itself.
 * That last part is best effort: ObjectFlags is not atomic, so it relies on the current platforms' handling of a plain store
 * followed by a full fence rather than on the C++ memory model.
 */

/** RAII scope installing the thread-local dependency context; saves and restores the previous value. */
class FScopedRenderProxyDependent
{
public:
	ENGINE_API explicit FScopedRenderProxyDependent(const IPrimitiveComponent* InConstructingComponent);
	ENGINE_API FScopedRenderProxyDependent(FSceneInterface* InBakingScene, FPrimitiveSceneInfo* InBakingPrimitive);
	ENGINE_API explicit FScopedRenderProxyDependent(EForceMaterializeRenderProxies);
	ENGINE_API ~FScopedRenderProxyDependent();

	FScopedRenderProxyDependent(const FScopedRenderProxyDependent&) = delete;
	FScopedRenderProxyDependent& operator=(const FScopedRenderProxyDependent&) = delete;

private:
	FRenderProxyDependencyContext PreviousContext;
};

/** The calling thread's current dependency context. */
ENGINE_API const FRenderProxyDependencyContext& GetRenderProxyDependencyContext();

} // namespace UE::MaterialInstance
