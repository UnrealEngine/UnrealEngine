// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ExecutionPhase.h"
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
	UE_API void ExecuteDelegate(float DeltaTime);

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
	UE_API void Initialize(ULevel* Level, ETickingGroup InTickGroup, const FString& InPhaseName, FExecutionPhase* ChainAfterPhase, const FString& ExecutionPhaseName = FString());

	/**
	 * Creates a stand alone execution phase: no tick function, continued through delegates and graph links.
	 *
	 * @param InPhaseName The phase name, used for diagnostics and the continuation node
	 */
	UE_API void InitializeStandAlone(const FString& InPhaseName);

	/**
	 * Destroys the execution phase and unregisters the tick function.
	 */
	UE_API void Deinitialize(FExecutionManager* Manager);

	FString PhaseName;
	FContinuableExecutionPhase* ExecutionPhase = nullptr;
	// Used for gettting called other moments than tick functions
	FDelegateHandle DelegateHandle;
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
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	TNonNullPtr<verse::tick_events> GetTickEvents() const
	{
		return TNonNullPtr(TickEvents.Get());
	}

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	
	FExecutionPhase* GetPrePhysics() const
	{
		return PrePhysics.ExecutionPhase;
	}
	// Tick function backing the PrePhysics phase, for external systems to order their ticks after it
	FTickFunction* GetPrePhysicsTickFunction()
	{
		return &PrePhysics;
	}
	FExecutionPhase* GetTransformComputation() const
	{
		return TransformComputation;
	}
	FExecutionPhase* GetPrePhysicsTransformUpdated() const
	{
		return PrePhysicsTransformUpdated;
	}
	FExecutionPhase* GetStartPhysics() const
	{
		return StartPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetDuringPhysics() const
	{
		return DuringPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetEndPhysics() const
	{
		return EndPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetPostPhysics() const
	{
		return PostPhysics.ExecutionPhase;
	} 
	FExecutionPhase* GetEndFrame() const
	{
		return EndFrame.ExecutionPhase;
	}

	/**
	 * Phase-or-global resolvers: the named execution window of the given world,
	 * or the global execution manager when the world, its execution subsystem, or the phase is unavailable.
	 */
	static UE_API IExecutionRegistrar& GetPrePhysicsTransformUpdatedOrGlobal(const UWorld* World);
	static UE_API IExecutionRegistrar& GetTransformComputationOrGlobal(const UWorld* World);
	static UE_API IExecutionRegistrar& GetEndFrameOrGlobal(const UWorld* World);

protected:

	friend class verse::tick_events;

	TObjectPtr<verse::tick_events> TickEvents;

	UPROPERTY()
	TObjectPtr<UExecutionSubsystem>	ExecutionSystem;
	
	FWorldExecutionPhase PrePhysics;
	/** Stand-alone graph computing the transform hierarchy; scheduled between the Gameplay and TransformUpdated windows, and at the entry of the EndFrame window. */
	FStandAloneExecutionPhase* TransformComputation = nullptr;
	/** Window at the end of the PrePhysics tick: consumers of the finalized transforms run here, right before the physics simulation. */
	FExecutionPhase* PrePhysicsTransformUpdated = nullptr;
	FWorldExecutionPhase StartPhysics;
	FWorldExecutionPhase DuringPhysics;
	FWorldExecutionPhase EndPhysics;
	FWorldExecutionPhase PostPhysics;
	FWorldExecutionPhase EndFrame;
};

#undef UE_API
