// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "MassCharacterProcessors.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

class APlayerController;
struct FMassCharacterPawnReplicationFilterSharedFragment;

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

private:
	/** Viewpoints of every local player sharing one client connection. Split-screen guests all
	 *  contribute, so an entity takes the highest score across their cameras. */
	struct FConnectionViewers
	{
		/** First PC seen on this connection; the stored client config is looked up by it. Split-screen
		 *  guests share process-global cvars, so any local PC on the connection is equivalent. */
		TWeakObjectPtr<APlayerController> ConfigBearingPC;

		// Inline up to 4 viewers per connection (split-screen cap) so the common case avoids heap.
		TArray<FVector, TInlineAllocator<4>> CameraLocations;
		TArray<FVector, TInlineAllocator<4>> CameraDirections;
		TArray<FVector, TInlineAllocator<4>> PawnLocations;
	};

	struct FProximityCandidate
	{
		FMassEntityHandle EntityHandle;
		double SqrDistance = 0.0;
	};

	// Scratch buffers for Execute, held per-processor rather than as function-local statics so two
	// worlds in one process (PIE server+client, a server hosting several worlds) do not share them.
	// Contents are rebuilt from scratch every tick; only the allocations are meant to persist.
	TMap<uint32, FConnectionViewers> ViewersByConnection;
	TArray<float> EntitySignificances;
	TArray<FMassEntityHandle> EntityHandles;
	TArray<FProximityCandidate> ProximityCandidates;
	TSet<FMassEntityHandle> ForcedSet;
	TArray<float> NonForcedSignificances;

	/** Throttles the missing-owning-connection warning to one line per processor instance. */
	bool bWarnedMissingOwningConnection = false;

	/** Logs once when locked pawns holding their decision first push a connection over MaxPawns non-owned pawns. */
	void ReportLockedPawnsOverMax(const FMassCharacterPawnReplicationFilterSharedFragment* Config, uint32 ClientConnectionId,
		int32 ReplicatedCount, int32 MaxPawns, int32 LockedReplicatedCount);

	// Config and connection pairs currently over Max, so each burst logs once.
	TSet<TPair<const FMassCharacterPawnReplicationFilterSharedFragment*, uint32>> LockedOverMaxConnections;

	// Entities grouped by the shared fragment instance bound to their chunk, and the per-archetype
	// collections built from each group, to make sure we don't walk through all entities several times.
	TMap<const FMassCharacterPawnReplicationFilterSharedFragment*, TArray<FMassEntityHandle>> HandlesByConfig;
	TMap<const FMassCharacterPawnReplicationFilterSharedFragment*, TArray<FMassArchetypeEntityCollection>> CollectionsByConfig;
};

/** Binds tagged client entities through UMassCharacterSubsystem::BindVisualization in the frame their object references land. */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Visualization Init"))
class UMassCharacterVisInitProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterVisInitProcessor();

	/** Adds what an entity needs, besides FMassCharacterClientVisInitTag, for this processor to bind it. */
	static UE_API void AddBindingRequirements(FMassFragmentRequirements& Requirements);

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	/** Resets and rebinds the chunk's bound entities, whose handles were freed by a cleared or replaced visualization component. */
	static void RebindBoundEntities(FMassExecutionContext& ChunkContext);

	FMassEntityQuery EntityQuery;

	// Runs only in frames after the visualization component was cleared or replaced. Covers every entity BindVisualization can bind.
	FMassEntityQuery RebindAllQuery;
};

/** Places client entities' attachment set instances, which UMassVisualizationComponent attaches to their body instances. */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Attachment Instances"))
class UMassCharacterAttachmentInstanceProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterAttachmentInstanceProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};


#undef UE_API
