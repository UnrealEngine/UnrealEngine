// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "MassSignalProcessorBase.h"
#include "UObject/NameTypes.h"
#include "MassPhysicsProcessors.generated.h"

struct FMassEntityManager;
struct FMassExecutionContext;

namespace UE::Mass::ProcessorGroupNames
{
	inline const FName SetupBatchedInitializations = FName(TEXT("SetupBatchedInitializations"));

	inline const FName ProcessBatchedInitializations = FName(TEXT("ProcessBatchedInitializations"));
} // UE::Mass::ProcessorGroupNames

/**
 * Processor responsible for batching individual BodyInstance owner into a single initialization request.
 */
UCLASS()
class UMassPhysicsBodyInstancesBatcher : public UMassProcessor
{
	GENERATED_BODY()

public:
	explicit UMassPhysicsBodyInstancesBatcher(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassArchetypeHandle BatchInitializationRequestArchetype;
	FMassEntityQuery EntityQuery;
};

/**
 * Processor responsible for initializing batches of FBodyInstances.
 */
UCLASS()
class UMassPhysicsBodyInstancesBatchInitializer : public UMassProcessor
{
	GENERATED_BODY()

public:
	explicit UMassPhysicsBodyInstancesBatchInitializer(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Processor responsible to monitor changes to body instances configurations to trigger a re-initialization of the instance.
 */
UCLASS()
class UMassPhysicsBodyInstanceReInitializer : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	explicit UMassPhysicsBodyInstanceReInitializer(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Processor requesting a body instance re-initialization when the entity's collision settings value changes.
 * FVerseRigidBody swaps the collision settings without notifying observers, so the change reaches this processor as
 * UE::Mass::Signals::CollisionSettingsChanged rather than through UMassPhysicsBodyInstanceReInitializer.
 */
UCLASS()
class UMassPhysicsBodyInstanceCollisionSettingsChangedProcessor : public UMassSignalProcessorBase
{
	GENERATED_BODY()

public:
	explicit UMassPhysicsBodyInstanceCollisionSettingsChangedProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void SignalEntities(FMassEntityManager& EntityManager, FMassExecutionContext& Context, FMassSignalNameLookup& EntitySignals) override;
};
