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
}

/**
 * Owns the render state teardown sweep: MassEngine's processors create render state entities (ISM groups in particular) that no gameplay path owns,
 * so MassEngine releases them when the world goes away.
 * The sweep runs on OnPostWorldCleanup rather than in Deinitialize: subsystem deinitialization order is unspecified,
 * so by Deinitialize the entity subsystem's manager may already be gone,
 * while OnPostWorldCleanup fires before any subsystem deinitializes - components already unregistered, entity manager and FScene still alive,
 * which is exactly the window DestroyAllRenderStateEntities requires.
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

	FDelegateHandle PostWorldCleanupHandle;
};
