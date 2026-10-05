// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Templates/FunctionFwd.h"
#include "MoveLibrary/RollbackBlackboardWrappers.h"
#include "MovementModifier.h"
#include "MoverSimulationTypes.h"
#include "MoverSimulation.generated.h"

#define UE_API MOVER_API

class UMoverBlackboard;
class ULayeredMoveLogic;
struct FLayeredMoveInstance;
struct FMoverSyncState;
struct FMoverSimulationEventData;

/**
* WIP Base class for a Mover simulation.
* The simulation is intended to be the thing that updates the Mover
* state and should be safe to run on an async thread
*/
UCLASS(Abstract, MinimalAPI, BlueprintType)
class UMoverSimulation : public UObject
{
	GENERATED_BODY()

public:
	UE_API UMoverSimulation();

	UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	// Warning: the regular blackboard will be fully replaced by the rollback blackboard in the future
	UFUNCTION(BlueprintPure, Category = Mover)
	UE_API const UMoverBlackboard* GetBlackboard() const;

	// Warning: the regular blackboard will be fully replaced by the rollback blackboard in the future
	UFUNCTION(BlueprintPure, Category = Mover)
	UE_API UMoverBlackboard* GetBlackboard_Mutable();

	UFUNCTION(BlueprintPure, Category = Mover)
	UE_API FRollbackBlackboardSimWrapper GetRollbackBlackboardSimWrapper() const;

	// Get accessor for the blackboard to be used predictively. You can read from it, but any writes will be temporary and thrown away once prediction is finished.
	UFUNCTION(BlueprintPure, Category = Mover)
	UE_API FRollbackBlackboardSimWrapper GetRollbackBlackboardPredictionWrapper() const;

	// Queues a mode change for the next opportunity. This function is intended to be threadsafe and can be called from inside or outside of the simulation.
	UFUNCTION(BlueprintCallable, Category = Mover, meta=(BlueprintThreadSafe))
	virtual void QueueNextMode(FModeChangeParams ModeChangeParams) {}

	// Gets the anticipated next mode, either the next queued one or the current mode.
	UFUNCTION(BlueprintPure, Category = Mover, meta = (BlueprintThreadSafe))
	virtual FName GetNextModeName() const { return NAME_None; }

	virtual bool HasFeaturesWithTag(FGameplayTag TagToMatch, bool bRequireExactMatch) const { return false; }
	virtual void CancelFeaturesWithTag(FGameplayTag TagToCancel, bool bRequireExactMatch = false) {}

	/** Returns the current operational mode */
	EMoverOperationalMode GetOperationalMode() const { return OperationalMode; }

	/** Sets the operational mode. Calls OnOperationalModeChanged if the mode changes. */
	void SetOperationalMode(const EMoverOperationalMode InState)
	{
		if (OperationalMode != InState)
		{
			const EMoverOperationalMode PrevMode = OperationalMode;
			OperationalMode = InState;
			OnOperationalModeChanged(PrevMode, InState);
		}
	}

	/** Called when OperationalMode changes. Override to react to mode transitions. */
	virtual void OnOperationalModeChanged(EMoverOperationalMode OldMode, EMoverOperationalMode NewMode) {}

	/** Returns true if OperationalMode is set to Active */
	bool IsActive() const { return OperationalMode == EMoverOperationalMode::Active; }

	/** Sets the normalized up direction the simulation should use. Backends set this before each simulation tick. */
	void SetUpDirection(const FVector& InUpDirection) { UpDirection = InUpDirection; }

	/** Returns the up direction last set by the backend, or FVector::UpVector if none has been set */
	const FVector& GetUpDirection() const { return UpDirection; }

	/** Returns true if this simulation should be considered for reconciliation (corrections) */
	UE_API virtual bool CanReconcile() const;

	/**
	* Advances the simulation by one frame. Backends call this rather than DoSimulationTick so that work common to all
	* simulations can run first. May be called from any thread, depending on the backend.
	*/
	UE_API void SimulationTick(const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartData, FMoverTickEndData& EndData);

	// Registers a new movement mode for use in the simulation.
	UFUNCTION(BlueprintCallable, Category = Mover, meta = (BlueprintThreadSafe))
	virtual void RegisterMovementMode(FModeRegistrationParams ModeRegisterParams) {}

	// Unregisters a movement mode from the simulation
	UFUNCTION(BlueprintCallable, Category = Mover, meta = (BlueprintThreadSafe))
	virtual void UnregisterMovementMode(FModeRegistrationParams ModeRegisterParams) {}

	// Modifier management functions
	virtual const FMovementModifierBase* FindQueuedModifier(FMovementModifierHandle ModifierHandle) const { return nullptr; }
	virtual const FMovementModifierBase* FindQueuedModifierByType(const UScriptStruct* ModifierType) const { return nullptr; }
	virtual FMovementModifierHandle QueueMovementModifier(TSharedPtr<FMovementModifierBase> Modifier) { return FMovementModifierHandle(MODIFIER_INVALID_HANDLE); }
	virtual void CancelModifierFromHandle(FMovementModifierHandle ModifierHandle) {}

	// -------------------------------------------------------------------------
	// Thread-safe simulation-level staging queues.
	// GT queues here; backends/FSM consume with ConsumeQueuedXxx on the simulation thread.
	// -------------------------------------------------------------------------

	/** Queue a struct-based layered move (GT staging, write-locked). */
	UE_API void QueueLayeredMove(const FScheduledLayeredMove& Move);

	/** Queue a scheduled instant movement effect (GT staging, write-locked). */
	UE_API void QueueInstantMovementEffect(const FScheduledInstantMovementEffect& Effect);

	/** Queue an instanced layered move (GT staging, write-locked). */
	UE_API void QueueLayeredMoveInstance(TSharedPtr<FLayeredMoveInstance> MoveInstance);

	/** Consume all queued struct-based layered moves. Empties the queue under a write lock. */
	UE_API TArray<FScheduledLayeredMove> ConsumeQueuedLayeredMoves();

	/** Consume all queued instant movement effects. Empties the queue under a write lock. */
	UE_API TArray<FScheduledInstantMovementEffect> ConsumeQueuedInstantMovementEffects();

	/** Consume all queued instanced layered moves. Empties the queue under a write lock. */
	UE_API TArray<TSharedPtr<FLayeredMoveInstance>> ConsumeQueuedLayeredMoveInstances();

	// -------------------------------------------------------------------------
	// Layered move logic registry. The registered set belongs to the simulation thread. Changes are staged from the
	// game thread and applied at the start of the next simulation tick, by ProcessPendingRegistrations.
	// -------------------------------------------------------------------------

	/**
	* Stage a logic object for registration. If logic of the same class is already registered, a warning is logged and this
	* registration is ignored. The object must be created by the caller, since the simulation may tick on a thread where
	* creating UObjects is not allowed.
	*/
	UE_API void RegisterMoveLogicObject(ULayeredMoveLogic* MoveLogicObject);

	/** Stage removal of the registered logic of exactly this class. */
	UE_API void UnregisterMoveLogicClass(TSubclassOf<ULayeredMoveLogic> MoveLogicClass);

	/**
	* Calls Func with the registered logic objects while holding the registration read lock. Simulation thread only.
	* GC reports these objects under the write lock, so it can't clear entries while Func runs. Func must not stage or
	* process registrations. Entries can still be null if an earlier GC pass cleared them.
	*/
	UE_API void ReadRegisteredMoveLogicObjects(TFunctionRef<void(const TArray<TObjectPtr<ULayeredMoveLogic>>&)> Func) const;

	/**
	* Applies registration changes staged since it last ran. Simulation thread only. SimulationTick calls this at the start
	* of every tick; simulations with their own tick entry point (e.g. ChaosMover) must call it themselves. Code that drains
	* queued layered move instances on the simulation thread should call it again after draining and before binding them:
	* the game thread stages a registration before queuing a move that uses it, so this guarantees the drained moves' logic
	* is registered even if the simulation ticks concurrently with the game thread.
	*/
	UE_API void ProcessPendingRegistrations();

	// Registry queries. Safe to call from any thread. They answer as if all staged changes had already been applied: a
	// registration is reported as soon as it is staged, and is applied before any move queued after it is bound.

	/** Returns true if logic of exactly this class is registered or staged for registration. */
	UE_API bool IsMoveLogicClassRegistered(TSubclassOf<ULayeredMoveLogic> MoveLogicClass) const;

	/**
	* Returns the first registered logic object whose class is RequestedClass or a subclass of it, or null if there is none.
	* A move queued with that object's class is bound to that object, so per-object settings such as the instanced data
	* type should be read from it rather than from its class default object.
	*/
	UE_API const ULayeredMoveLogic* FindRegisteredMoveLogicObject(TSubclassOf<ULayeredMoveLogic> RequestedClass) const;

	/** Returns the classes of all registered logic. */
	UE_API TArray<TSubclassOf<ULayeredMoveLogic>> GetRegisteredMoveLogicClasses() const;

	/** Returns a copy of the registered logic objects. Safe to call from any thread. */
	UE_API TArray<TObjectPtr<ULayeredMoveLogic>> CopyRegisteredMoveLogicObjects() const;

	/**
	* Attempt to teleport to TargetTransform. The teleport is not guaranteed to happen. This function is meant to be called by an instant movement effect as part of its effect application.
	* If it succeeds a FTeleportSucceededEventData will be emitted, if it fails a FTeleportFailedEventData will be sent.
	* @param TimeStep The time step of the current step or substep being simulated. This will come from the ApplyMovementEffect function.
	* @param TargetTransform The transform to teleport to. In the case bUseActorRotation is true, the rotation of this transform will be ignored.
	* @param bUseActorRotation If true, the rotation will not be modified upon teleportation. If false, the rotation in TargetTransform will be used to orient the teleported.
	* @param OutputState This is the sync state that me modified as a result of the application of this effect. Like TimeStep, this should come from the ApplyMovementEffect function.
	*/
	UFUNCTION(BlueprintCallable, Category = Mover)
	virtual void AttemptTeleport(const FMoverTimeStep& TimeStep, const FTransform& TargetTransform, bool bUseActorRotation, FMoverSyncState& OutputState) {}

	// -------------------------------------------------------------------------
	// Simulation event system. Events are accumulated during a simulation tick 
	// and drained by backends for later game-thread dispatch.
	// -------------------------------------------------------------------------

	/** Add a simulation event. Calls ProcessSimulationEvent for immediate handling, then stores for later GT dispatch. */
	UE_API void AddEvent(TSharedPtr<FMoverSimulationEventData> Event);

	/** Read access to accumulated events. Typically used by derived classes for filtering before drain. */
	UE_API const TArray<TSharedPtr<FMoverSimulationEventData>>& GetEvents() const;

	/** Move all accumulated events out and clear the internal list. Call at end of sim tick to drain into output data. */
	UE_API TArray<TSharedPtr<FMoverSimulationEventData>> ConsumeEvents();


protected:
	UPROPERTY(Transient)
	TObjectPtr<UMoverBlackboard> Blackboard = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<URollbackBlackboard> RollbackBlackboard = nullptr;

	FRollbackBlackboardSimWrapper RollbackBlackboardSimWrapper;

	/** The current operational mode for this simulation */
	EMoverOperationalMode OperationalMode = EMoverOperationalMode::Active;

	/** Up direction for this simulation. See SetUpDirection. */
	FVector UpDirection = FVector::UpVector;

	/** Override to react to simulation events immediately when they are added (e.g. handling mode changes on the sim thread). */
	virtual void ProcessSimulationEvent(const FMoverSimulationEventData& EventData) {}


	/** Override to perform this simulation's work for a frame. Only called via SimulationTick. */
	virtual void DoSimulationTick(const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartData, FMoverTickEndData& EndData) {}

// TODO: These friend clases are temporary until the control flow changes to include a Simulation object consistently
friend class UMoverComponent;

private:
	/** Protects the three simulation-level staging queues below. */
	mutable FTransactionallySafeRWLock SimQueueLock;

	/** Struct-based layered moves staged by the GT, consumed by the FSM or ChaosMover backend each tick. */
	TArray<FScheduledLayeredMove> QueuedLayeredMoves;

	/** Instant movement effects staged by the GT, consumed by the FSM or ChaosMover backend each tick. */
	TArray<FScheduledInstantMovementEffect> QueuedInstantMovementEffects;

	/** Instanced layered moves staged by the GT (via MakeAndQueueLayeredMove), consumed each tick. */
	TArray<TSharedPtr<FLayeredMoveInstance>> QueuedLayeredMoveInstances;

	/** Events accumulated during the current simulation tick. Drained via ConsumeEvents() at end of tick. */
	TArray<TSharedPtr<FMoverSimulationEventData>> SimEvents;

	/** A staged registry change: registers MoveLogicObject, or removes the registered logic of MoveLogicClass. */
	struct FPendingMoveRegistration
	{
		TObjectPtr<ULayeredMoveLogic> MoveLogicObject;

		/** Reported to GC too: an unregistration holds only the class, and a Blueprint class can unload with its objects. */
		TObjectPtr<UClass> MoveLogicClass;

		/** Stored explicitly: GC nulls MoveLogicObject if the object is destroyed while the registration is staged. */
		bool bIsRegistration = false;
	};

	/** Collects the registered logic objects with staged changes applied. The caller must hold RegistrationLock. */
	void CollectRegisteredMoveLogicObjects(TArray<TObjectPtr<ULayeredMoveLogic>>& OutMoveLogicObjects) const;

	/** Collects the classes of the registered logic objects with staged changes applied. The caller must hold RegistrationLock. */
	void CollectRegisteredMoveLogicClasses(TArray<TSubclassOf<ULayeredMoveLogic>>& OutMoveLogicClasses) const;

	/** Returns the logic of exactly this class that is registered once staged changes are applied, or null. The caller must hold RegistrationLock. */
	ULayeredMoveLogic* FindRegisteredObjectOfExactClass(const UClass* MoveLogicClass) const;

	/** Protects PendingMoveRegistrations, and writes to RegisteredMoves. */
	mutable FTransactionallySafeRWLock RegistrationLock;

	/** Registry changes staged by the game thread, in the order they were made. */
	TArray<FPendingMoveRegistration> PendingMoveRegistrations;

	/**
	* Registered logic. Only ProcessPendingRegistrations adds or removes entries, and readers go through
	* ReadRegisteredMoveLogicObjects, which holds the read lock. Reported to GC in AddReferencedObjects rather than as a
	* UPROPERTY, so that GC takes the write lock while it clears entries and can't do so during a read. Entries cleared by
	* an earlier GC pass are null until the next ProcessPendingRegistrations prunes them, so readers must tolerate null.
	*/
	TArray<TObjectPtr<ULayeredMoveLogic>> RegisteredMoves;
};

#undef UE_API
