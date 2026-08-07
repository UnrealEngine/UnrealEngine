// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "MassCharacterProcessors.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

/**
 * 
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Smooth Replication Transform"))
class UMassCharacterSmoothReplicationTransformProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterSmoothReplicationTransformProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/** Buffered interpolation alternative to UMassCharacterSmoothReplicationTransformProcessor.
 *  Renders with a deliberate time delay so we interpolate between known-good snapshots
 *  instead of always extrapolating. Extrapolation is used only as a fallback when the
 *  buffer runs dry (late/missing packets). */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Buffered Interpolation Transform"))
class UMassCharacterBufferedInterpTransformProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterBufferedInterpTransformProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/** Copies the server-authoritative FTransformFragment location/yaw into the
 *  FMassCharacterReplicatedTransformFragment members that go on the wire. Runs server-only in
 *  PrePhysics after SyncWorldToMass (so the transform reflects this frame's motion) and before the
 *  PostPhysics MassIris sync that commits the fragment for replication. */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Server Transform Extract"))
class UMassCharacterServerTransformExtractProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterServerTransformExtractProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

UCLASS(MinimalAPI, meta = (DisplayName = "Character Instance Updater"))
class UMassCharacterInstanceProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UE_API UMassCharacterInstanceProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

UCLASS(MinimalAPI, meta = (DisplayName = "Character Instanced Animation Calculator"))
class UMassCharacterInstancedAnimationCalculatorProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UE_API UMassCharacterInstancedAnimationCalculatorProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

UCLASS(MinimalAPI, meta = (DisplayName = "Character Instanced Animation Updater"))
class UMassCharacterInstancedAnimationProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UE_API UMassCharacterInstancedAnimationProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

// Observes FMassCharacterVisualizationFragment removal to clean up ISKM instances in the
// representation subsystem when a Mass Character entity is destroyed. The base
// UMassRepresentationFragmentDestructor only handles actor-based representations.
UCLASS(MinimalAPI, meta = (DisplayName = "Character Visualization Instance Remover"))
class UMassCharacterVisualizationInstanceRemover : public UMassObserverProcessor
{
	GENERATED_BODY()
public:
	UE_API UMassCharacterVisualizationInstanceRemover();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

UCLASS(MinimalAPI, meta = (DisplayName = "Character Pawn Replication Filter"))
class UMassCharacterPawnReplicationFilterProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UE_API UMassCharacterPawnReplicationFilterProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	/** Wipes per-entity ConnectionId-keyed state queued by the subsystem since the last tick. */
	void CleanupStaleConnectionIds(FMassExecutionContext& Context, bool bHasEntities);

	FMassEntityQuery EntityQuery;
};



#undef UE_API
