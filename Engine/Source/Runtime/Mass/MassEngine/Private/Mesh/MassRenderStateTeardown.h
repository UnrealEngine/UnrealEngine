// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "MassRenderStateTeardown.generated.h"

struct FMassEntityManager;

namespace UE::MassEngine::Mesh
{
	/**
	 * Destroys every remaining entity holding render state, releasing their scene proxies through the regular destroy observers, then flushes the resulting commands.
	 * Must run during world teardown after gameplay entity teardown completes and while the FScene is still alive:
	 * proxies must leave the scene before it is deleted (its destructor checks no primitive remains),
	 * and entity manager deinitialization discards pending commands without running observers.
	 * Covers in particular the ISM group entities created by UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor, which no gameplay teardown path owns.
	 * The internal flushes are load-bearing: instance entities must be destroyed and their deferred commands drained before the linked group entities go away.
	 * Sequencing is owned by UMassRenderStateTeardownSubsystem below; call this directly only from a context that can prove the same ordering.
	 */
	void DestroyAllRenderStateEntities(FMassEntityManager& EntityManager);

	/**
	 * Calls FMassRenderStateHelper::MarkRenderStateDirty on every entity still holding an FMassRenderStateFragment,
	 * destroying each proxy synchronously (not merely signaling) before UMassRenderStateDirtyUpdateProcessor rebuilds
	 * it on its next tick through the same tag/archetype-consistent path a live visual-property change already uses.
	 * The synchronous destroy matters here: this sweep also runs off a material shader-map recompile completing,
	 * and a stale proxy must not survive to dispatch against the uniform state the recompile just replaced.
	 * Call only once whatever global state the refresh needs to observe has already changed.
	 */
	void RefreshAllRenderStateEntities(FMassEntityManager& EntityManager);
}

/**
 * Owns two Mass-side reactions to engine-wide render-state invalidation, neither of which any gameplay path owns:
 *
 * - Teardown: MassEngine's processors create render state entities (ISM groups in particular) with no gameplay
 *   owner, so MassEngine releases them when the world goes away.
 *   Runs on OnPostWorldCleanup rather than in Deinitialize: subsystem deinitialization order is unspecified, so
 *   by Deinitialize the entity subsystem's manager may already be gone, while OnPostWorldCleanup fires before
 *   any subsystem deinitializes - components already unregistered, entity manager and FScene still alive, which
 *   is exactly the window DestroyAllRenderStateEntities requires.
 * - Refresh: Mass render-state helpers are neither UActorComponents nor IPrimitiveComponent AddImplementer
 *   registrants, so they are invisible to FGlobalComponentReregisterContext/FGlobalComponentRecreateRenderStateContext's
 *   sweeps (e.g. FScene recreation, package reload, r.CustomDepth-style CVar toggles, a material
 *   shader-map recompile completing via UMaterial::PostEditChangeProperty).
 *   Subscribing to both classes' Destroyed delegates and refreshing every render-state entity closes that gap
 *   without handing either sweep a raw pointer to a Mass-owned helper.
 */
UCLASS()
class UMassRenderStateTeardownSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

protected:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void OnPostWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	void OnGlobalRenderStateInvalidationEnded();

	FDelegateHandle PostWorldCleanupHandle;
	FDelegateHandle GlobalReregisterDestroyedHandle;
	FDelegateHandle GlobalRecreateRenderStateDestroyedHandle;
};
