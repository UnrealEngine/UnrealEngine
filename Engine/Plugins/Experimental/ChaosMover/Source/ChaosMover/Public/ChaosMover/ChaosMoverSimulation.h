// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Declares.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMoverStateMachine.h"
#include "MoveLibrary/MovementMixer.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoverSimulation.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "PhysicsEngine/ConstraintInstance.h"

#include "ChaosMoverSimulation.generated.h"

namespace Chaos
{
	class FCharacterGroundConstraintProxy;
	class FJointConstraintPhysicsProxy;
	class FCollisionContactModifier;
}

UCLASS(BlueprintType)
class CHAOSMOVER_API UChaosMoverSimulation : public UMoverSimulation
{
	GENERATED_BODY()

public:
	UChaosMoverSimulation();

	virtual void OnMovementModeChanged(FName PreviousMovementModeName, TWeakObjectPtr<UBaseMovementMode> PreviousMovementMode, FName NextMovementModeName, TWeakObjectPtr<UBaseMovementMode> NextMovementMode);

	// Returns the local simulation input MoverDataCollection, to read local non networked data passed to the simulation by the gameplay thread
	UFUNCTION(BlueprintPure, Category = Mover)
	const FMoverDataCollection& GetLocalSimInput() const;

	// Returns the local simulation input MoverDataCollection, to pass local non networked data to the simulation
	// Only available from the gameplay thread
	UFUNCTION(BlueprintPure, Category = Mover)
	FMoverDataCollection& GetLocalSimInput_Mutable();

	UFUNCTION(BlueprintPure, Category = Mover)
	const UBaseMovementMode* GetCurrentMovementMode() const;

	UFUNCTION(BlueprintPure, Category = Mover)
	const UBaseMovementMode* FindMovementModeByName(const FName& Name) const;

	UFUNCTION(BlueprintCallable, CustomThunk, Category = Mover, meta = (CustomStructureParam = "EffectAsRawData", AllowAbstract = "false", DisplayName = "Queue Instant Movement Effect"))
	void K2_QueueInstantMovementEffect(UPARAM(DisplayName = "Instant Movement Effect") const int32& EffectAsRawData);
	DECLARE_FUNCTION(execK2_QueueInstantMovementEffect);

	// Queue a Instant Movement Effect to take place at the end of this frame or start of the next subtick - whichever happens first
	void QueueInstantMovementEffect(TSharedPtr<FInstantMovementEffect> Move);

	struct FInitParams
	{
		TMap<FName, TWeakObjectPtr<UBaseMovementMode>> ModesToRegister;
		TArray<TWeakObjectPtr<UBaseMovementModeTransition>> TransitionsToRegister;
		FMoverSyncState InitialSyncState;
		FName StartingMovementMode = NAME_None;
		TWeakObjectPtr<UNullMovementMode> NullMovementMode = nullptr;
		TWeakObjectPtr<UImmediateMovementModeTransition> ImmediateModeTransition = nullptr;
		TWeakObjectPtr<UMovementMixer> MovementMixer = nullptr;
		Chaos::FCharacterGroundConstraintProxy* CharacterConstraintProxy = nullptr;
		Chaos::FJointConstraintPhysicsProxy* PathTargetConstraintProxy = nullptr;
		Chaos::FSingleParticlePhysicsProxy* PathTargetKinematicEndPointProxy = nullptr;
		Chaos::FConstPhysicsObjectHandle PhysicsObject = nullptr;
		Chaos::FPhysicsSolver* Solver = nullptr;
		UWorld* World = nullptr;
	};

	void Init(const FInitParams& InitParams);
	void Deinit();
	void SimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData);
	void ModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) const;

	void GetAndClearQueuedModeChangeEvents(TArray<UE::ChaosMover::FMovementModeChangeEvent>& OutModeChangedEvents);

	void InitNetInputData(const FMoverInputCmdContext& InNetInputCmd);
	void ApplyNetInputData(const FMoverInputCmdContext& InNetInputCmd);
	void BuildNetInputData(FMoverInputCmdContext& OutNetInputCmd) const;
	void ApplyNetStateData(const FMoverSyncState& InNetSyncState);
	void BuildNetStateData(FMoverSyncState& OutNetSyncState) const;

	//~ Debugging Util functions
	// Collection for holding extra debug data, that will be sent to the Chaos Visual Debugger for debugging
	UFUNCTION(BlueprintPure, Category = Mover)
	FMoverDataCollection& GetDebugSimData();
	//~ End of Debugging Util functions

protected:
	virtual void OnInit();
	virtual void OnDeinit();
	virtual void OnPreSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData);
	virtual void OnSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData);
	virtual void OnPostSimulationTick(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData);
	virtual void OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) const;

	// Character-like movement sim steps
	virtual void PreSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData);
	virtual void PostSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData);
	virtual void PostSimulationTickCharacterConstraint(const IChaosCharacterConstraintMovementModeInterface& CharacterConstraintMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData);

	// Pathed movement sim steps (kinematic or constrained)
	virtual void PostSimulationTickPathedMovement(const IChaosPathedMovementModeInterface& ConstraintMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData);

	Chaos::FPBDRigidParticleHandle* GetControlledParticle() const;

	void EnqueueModeChangeEvent(const UE::ChaosMover::FMovementModeChangeEvent& MovementModeChangeEvent);

	// Object State.
	// In kinematic mode, the updated primitive component needs both its SimulatePhysics and UpdateKinematicFromSimulation options checked
	void SetControlledParticleDynamic();
	void SetControlledParticleKinematic();
	bool IsControlledParticleDynamic() const;
	bool IsControlledParticleKinematic() const;

	// Character ground constraint
	void EnableCharacterConstraint();
	void DisableCharacterConstraint();

	// Path target constraint
	void EnablePathTargetConstraint();
	void DisablePathTargetConstraint();

	void TraceMoverData(const UE::ChaosMover::FSimulationOutputData& OutputData);

	// State structs
	FMoverSyncState CurrentSyncState;
	// Data internal to the simulation
	FMoverDataCollection InternalSimData;
	// Local input data, usually sent by the gameplay side locally, that is not expected to differ from that on the server so doesn't warrant networking
	FMoverDataCollection LocalSimInput;
	// Debug Data collection, sent to Chaos Visual Debugger when Trace Extra Sim Debug Data is selected
	FMoverDataCollection DebugSimData;

	// Movement mode state machine
	UE::ChaosMover::FMoverStateMachine StateMachine;

	// Optional movement mixer
	TWeakObjectPtr<UMovementMixer> MovementMixerWeakPtr = nullptr;

	// Controlled physics object
	Chaos::FConstPhysicsObjectHandle PhysicsObject = nullptr;

	// Character ground constraint
	Chaos::FCharacterGroundConstraintProxy* CharacterConstraintProxy = nullptr;

	// Path target constraint, for movement following a path in a physics based manner
	Chaos::FJointConstraintPhysicsProxy* PathTargetConstraintProxy = nullptr;
	Chaos::FSingleParticlePhysicsProxy* PathTargetKinematicEndPointProxy = nullptr;

	Chaos::FPhysicsSolver* Solver = nullptr;
	UWorld* World = nullptr;

private:
	FMoverInputCmdContext InputCmd;

	// This queue is used to record movement mode transitions and postpone the execution of their callbacks
	// This implementation is flawed, even with a mutex, we need to implement differently
	TArray<UE::ChaosMover::FMovementModeChangeEvent> QueuedModeChangeEvents;
	// FinalizeFrame and the next physics tick can be concurrent so QueuedModeChangeEvents access was not thread safe
	// This mutex lock is just temporary to prevent crashes
	// TODO: Implement a lockless solution (output the mode changed events as part of sim output instead)
	mutable FRWLock ModeChangedEventsLock;

	bool bInputCmdOverridden = false;
};
