// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/ObserverProcessor.h"
#include "Mass/ProcessingTypes.h"
#include "MassSignalProcessorBase.h"
#include "AI/MassEngineNavigationFragments.h"

#include "MassEngineNavigationProcessors.generated.h"

struct FMassEntityManager;
struct FMassExecutionContext;

/**
 * Processor responsible for registering new NavigationElement representing Mass entities that are relevant to the AI navigation system
 * and adding the FMassNavigationRelevantFragment fragment to the entities.
 */
UCLASS()
class UMassNavigationElementProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassNavigationElementProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual EProcessorExecutionFlags GetExecutionFlagsInternal(TNotNull<const UObject*> Owner) const override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery NewRelevantEntityQuery;
};

/**
 * Processor responsible for updating NavigationElement representing Mass entities that are relevant to the AI navigation system
 * when one of its core property gets modified (e.g., transform, mesh, navigation bounds, etc.)
 * This processor subscribes to the following signals to perform an update:
 * - UE::Mass::Signals::TransformChanged
 * - UE::Mass::Signals::MeshChanged
 * - UE::Mass::Signals::CollisionSettingsChanged
 * On those two signals it also evaluates tagged non-relevant entities and registers the ones that became relevant.
 * To avoid rebuilding navigation every frame for a moving entity, the element is removed from the navmesh while the
 * entity moves and only (re)added once it has settled (see the mass.navigation.ThrottleDirtyUpdates cvar). Settling is
 * detected by scheduling a delayed internal signal on the entity whenever it moves.
 */
UCLASS()
class UMassDirtyNavigationRelevantUpdateProcessor : public UMassSignalProcessorBase
{
	GENERATED_BODY()

public:
	UMassDirtyNavigationRelevantUpdateProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual EProcessorExecutionFlags GetExecutionFlagsInternal(TNotNull<const UObject*> Owner) const override;
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void SignalEntities(FMassEntityManager& EntityManager, FMassExecutionContext& Context, FMassSignalNameLookup& EntitySignals) override;

	FMassEntityQuery EvaluatedEntityQuery;
};

/**
 * Observer releasing the navigation element when FMassNavigationRelevantFragment leaves an entity (removal or destruction).
 * @todo A removal or destruction issued under an observer lock or a creation context is buffered or dropped by
 *       FMassObserverManager and leaks the element; removals routed through FMassCommandBuffer::Flush always reach this observer.
 */
UCLASS()
class UMassNavigationElementReleaser : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassNavigationElementReleaser();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Observer clearing the navigation evaluation (FMassNavigationEvaluatedTag and, when present, FMassNavigationRelevantFragment)
 * from entities that lost their collision settings, static mesh or transform fragment.
 * UMassNavigationElementProcessor evaluates the entity again once it holds all three again.
 * A writer replacing one of these fragments on a live entity must swap with EMassSharedFragmentSwapNotification::Silent;
 * a notifying swap is reported as a removal and drops the navigation fragment.
 */
UCLASS()
class UMassNavigationRelevanceLostObserver : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassNavigationRelevanceLostObserver();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};
