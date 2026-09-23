// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeExecutionPhase.h"
#include "Entity.h"
#include "Subsystems/WorldSubsystem.h"
#include "TickEvents.h"

#include "ExecutionEngine.generated.h"

#define UE_API ENTITY_API

class UWorldExecutionSubsystem;

USTRUCT()
struct FWorldExecutionPhase : public FTickFunction
{
	GENERATED_BODY()

	UE_API FWorldExecutionPhase();

protected:
	UE_API virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;

	UE_API virtual FString DiagnosticMessage() override;
	UE_API virtual FName DiagnosticContext(bool bDetailed) override;

	friend class UWorldExecutionSubsystem;

public:

	/**
	 * Sets up the tick function and creates the continuable execution phase.
	 *
	 * @param Level The level whose tick the phase tick function registers with
	 * @param InTickGroup The tick group the phase tick function runs in
	 * @param InPhaseName The tick function phase name, used for diagnostics and the continuation node
	 * @param ChainAfterPhase The phase this one's continuation runs after, or nullptr for the chain head
	 * @param ExecutionPhaseName The graph phase name; defaults to InPhaseName when empty
	 */
	UE_API void Initialize(ULevel* Level, ETickingGroup InTickGroup, const FString& InPhaseName, IExecutionPhase* ChainAfterPhase, const FString& ExecutionPhaseName = FString());

	/**
	 * Destroys the execution phase and unregisters the tick function.
	 */
	UE_API void Deinitialize(FExecutionManager* Manager);

	FString PhaseName;
	// The tick window: a continuable phase chained after the previous tick's, or the stand alone chain head
	IContinuableExecutionPhase* ExecutionPhase = nullptr;
};

// It is unsafe to copy FTickFunctions and any subclasses of FTickFunction should specify the type trait WithCopy = false
template<>
struct TStructOpsTypeTraits<FWorldExecutionPhase> : public TStructOpsTypeTraitsBase2<FWorldExecutionPhase>
{
	enum
	{
		WithCopy = false
	};
};

UCLASS(MinimalAPI)
class UWorldExecutionSubsystem :  public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual ~UWorldExecutionSubsystem();

	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual void BeginDestroy() override;
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	TNonNullPtr<verse::tick_events> GetTickEvents() const
	{
		return TNonNullPtr(TickEvents.Get());
	}

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	IExecutionPhase* GetPrePhysics() const
	{
		return PrePhysics.ExecutionPhase;
	}
	// Tick function backing the PrePhysics phase, for external systems to order their ticks after it
	FTickFunction* GetPrePhysicsTickFunction()
	{
		return &PrePhysics;
	}
	IExecutionPhase* GetTransformComputation() const
	{
		return TransformComputation;
	}
	ICompositeExecutionPhase* GetPrePhysicsTransformUpdated() const
	{
		return PrePhysicsTransformUpdated;
	}
	IExecutionPhase* GetPhysicsTransformUpdate() const
	{
		return PhysicsTransformUpdate;
	}
	IExecutionPhase* GetStartPhysics() const
	{
		return StartPhysics.ExecutionPhase;
	}
	IExecutionPhase* GetDuringPhysics() const
	{
		return DuringPhysics.ExecutionPhase;
	}
	IExecutionPhase* GetEndPhysics() const
	{
		return EndPhysics.ExecutionPhase;
	}
	IExecutionPhase* GetPostPhysics() const
	{
		return PostPhysics.ExecutionPhase;
	}
	FStandAloneCompositeExecutionPhase* GetEndFrame() const
	{
		return EndFrame;
	}

	/**
	 * Phase-or-global resolvers: the named execution window of the given world,
	 * or the global execution manager when the world, its execution subsystem, or the phase is unavailable.
	 * Composite windows resolve to their Main sub phase.
	 */
	static UE_API IExecutionRegistrar& GetPrePhysicsTransformUpdatedOrGlobal(const UWorld* World);
	static UE_API IExecutionRegistrar& GetPhysicsTransformUpdateOrGlobal(const UWorld* World);
	static UE_API IExecutionRegistrar& GetTransformComputationOrGlobal(const UWorld* World);
	static UE_API IExecutionRegistrar& GetEndFrameOrGlobal(const UWorld* World);

	/**
	 * Runs any pending transform propagation and physics-body transform pushes immediately,
	 * so a physics query issued between a gameplay move and the end of the PrePhysics tick sees the moved bodies.
	 * Signal-gated: a no-op when nothing changed since the last run.
	 * Runs the graphs without delivering the frame's deferred signals, so a node registered this frame keeps its signal for the next Execute.
	 * Transactional: inside a Verse transaction (server AutoRTFM builds) the flush runs closed, so a failing
	 * context rolls its pushes back together with the moves that caused them.
	 * SceneGraph.FlushPhysicsTransformsOnQuery=0 makes it a no-op, restoring the pre-flush query behavior.
	 */
	static UE_API void FlushPhysicsTransforms(const UWorld* World);

protected:

	friend class verse::tick_events;

	TObjectPtr<verse::tick_events> TickEvents;

	UPROPERTY()
	TObjectPtr<UExecutionSubsystem>	ExecutionSystem;

	FWorldExecutionPhase PrePhysics;
	/**
	 * Stand-alone graph computing the transform hierarchy.
	 * Linked at the entry of the PrePhysicsTransformUpdated and EndFrame windows.
	 */
	FStandAloneExecutionPhase* TransformComputation = nullptr;
	/**
	 * Links running TransformComputation in the PrePhysicsTransformUpdated and EndFrame Pre sub phases.
	 * Released before the phase and the windows they anchor to.
	 */
	FUpdateConnector TransformComputationPrePhysicsLink;
	FUpdateConnector TransformComputationEndFrameLink;
	/**
	 * Window at the end of the PrePhysics tick: consumers of the finalized transforms run in its Main sub phase,
	 * right before the physics simulation.
	 * Its Pre sub phase hosts the graphs that must run ahead of them.
	 */
	FCompositeExecutionPhase* PrePhysicsTransformUpdated = nullptr;
	/**
	 * Stand-alone graph pushing the finalized transforms onto physics bodies.
	 * Linked into the PrePhysicsTransformUpdated Pre sub phase after TransformComputation,
	 * and continued on demand by physics queries.
	 */
	FStandAloneExecutionPhase* PhysicsTransformUpdate = nullptr;
	/**
	 * Link running PhysicsTransformUpdate in the PrePhysicsTransformUpdated Pre sub phase.
	 * Released before the TransformComputation link it is ordered after, the phase, and the window it anchors to.
	 */
	FUpdateConnector PhysicsTransformUpdateLink;
	FWorldExecutionPhase StartPhysics;
	FWorldExecutionPhase DuringPhysics;
	FWorldExecutionPhase EndPhysics;
	FWorldExecutionPhase PostPhysics;
	/**
	 * Stand-alone window continued at the end of the world tick through EndFrameDelegateHandle.
	 * Its Pre sub phase hosts the TransformComputation entry link.
	 */
	FStandAloneCompositeExecutionPhase* EndFrame = nullptr;
	FDelegateHandle EndFrameDelegateHandle;

	/** Removes the end frame delegate from whichever world delegate it was bound to. */
	void UnregisterEndFrameDelegate();

	/** Releases the delegate, the links and every phase Initialize created; a no-op once they are gone. */
	void ReleasePhases(FExecutionManager& Manager);
};

#undef UE_API
