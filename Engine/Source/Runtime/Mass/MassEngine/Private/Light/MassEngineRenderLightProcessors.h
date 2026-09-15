// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "MassSignalProcessorBase.h"

#include "MassEngineRenderLightProcessors.generated.h"

struct FMassEntityManager;
struct FMassExecutionContext;

/**
 * Builds the derived light render state from the authored light fragments.
 *
 * Runs in the SetupRenderState group, mirroring UMassStaticMeshSetupRenderStateProcessor.
 * Each entity is picked up exactly once, dropping out of the query as soon as the deferred FMassLightRenderStateFragment add lands.
 * An entity whose light type nothing can present gets FMassLightUnsupportedTag instead and is logged once.
 */
UCLASS()
class UMassLightSetupRenderStateProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassLightSetupRenderStateProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Adds each light's FLightSceneProxy to the scene, batching the whole pass into one BatchAddLights.
 *
 * Reads only the render state fragment and the transform: everything else the add needs was folded into the helper at setup.
 * The scene comes from the entity manager's world, the same place the destroy passes take it from.
 * Entities stay in the query until tagged, which is also how a dirtied light gets rebuilt.
 */
UCLASS()
class UMassCreateLightRenderStateProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassCreateLightRenderStateProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Updates a light's render state in response to a change signal.
 *
 * Listens for:
 * - UE::Mass::Signals::TransformChanged, applied to the live proxy in place
 * - UE::Mass::Signals::LightDynamicPropertyChanged, applied in place when the helper can (see FMassLocalLightRenderStateHelper::TryBuildRadianceUpdate)
 * - UE::Mass::Signals::LightRenderStateInvalidated, which destroys the proxy for the create pass to rebuild, or drops the render state on a light type change
 * The in-place updates reach the scene in one batch each per signalled archetype (FSceneInterface::BatchUpdateLightTransforms and BatchUpdateLightColors).
 */
UCLASS()
class UMassLightUpdateRenderStateProcessor : public UMassSignalProcessorBase
{
	GENERATED_BODY()

public:
	UMassLightUpdateRenderStateProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void SignalEntities(FMassEntityManager& EntityManager, FMassExecutionContext& Context, FMassSignalNameLookup& EntitySignals) override;
};

/**
 * Releases the scene proxy when a light's render state fragment goes away, whether through explicit removal or entity destruction.
 */
UCLASS()
class UMassLightDestroyProxyProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassLightDestroyProxyProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Strips the derived light render state once the authored fragments are removed, so an entity that stops being a light stops rendering as one.
 * Mirrors UMassStaticMeshDestroyRenderStateProcessor.
 */
UCLASS()
class UMassLightDestroyRenderStateProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassLightDestroyRenderStateProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};
