// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Declares.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMoverStateMachine.h"
#include "MoveLibrary/MovementMixer.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "ChaosMoverSimulation.generated.h"

namespace Chaos
{
	class FCharacterGroundConstraintProxy;
	class FCollisionContactModifier;
}

namespace UE::ChaosMover
{
	struct FMovementModeChangeEvent;
}

UCLASS(BlueprintType)
class CHAOSMOVER_API UChaosMoverSimulation : public UObject
{
	GENERATED_BODY()

public:

	UChaosMoverSimulation();

	UFUNCTION(BlueprintPure, Category = Mover)
	const UMoverBlackboard* GetBlackboard() const;

	UFUNCTION(BlueprintPure, Category = Mover)
	UMoverBlackboard* GetBlackboard_Mutable();

	UFUNCTION(BlueprintPure, Category = Mover)
	const FMoverDataCollection& GetLocalSimInput() const;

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
		Chaos::FConstPhysicsObjectHandle PhysicsObject = nullptr;
		Chaos::FPhysicsSolver* Solver = nullptr;
		UWorld* World = nullptr;
	};

	void Init(const FInitParams& InitParams);
	void Deinit();
	void SimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData);
	void ModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) const;

	const TArray<UE::ChaosMover::FMovementModeChangeEvent>& GetQueuedModeChangeEvents() const;
	void ClearQueuedModeChangeEvents();

	void InitNetInputData(const FMoverInputCmdContext& InNetInputCmd);
	void ApplyNetInputData(const FMoverInputCmdContext& InNetInputCmd);
	void BuildNetInputData(FMoverInputCmdContext& OutNetInputCmd) const;
	void ApplyNetStateData(const FMoverSyncState& InNetSyncState);
	void BuildNetStateData(FMoverSyncState& OutNetSyncState) const;

protected:
	virtual void OnInit();
	virtual void OnDeinit();
	virtual void OnPreSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData);
	virtual void OnSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData);
	virtual void OnPostSimulationTick(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData);
	virtual void OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) const;

	virtual void PreSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData);
	virtual void PostSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData);
	virtual void PostSimulationTickCharacterConstraint(const IChaosCharacterConstraintMovementModeInterface& CharacterConstraintMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData);

	Chaos::FPBDRigidParticleHandle* GetControlledParticle() const;
	void EnableCharacterConstraint();
	void DisableCharacterConstraint();

	FMoverSyncState CurrentSyncState;
	FMoverDataCollection InternalSimData;
	FMoverDataCollection LocalSimInput;

	UE::ChaosMover::FMoverStateMachine StateMachine;

	UPROPERTY(Transient)
	TObjectPtr<UMoverBlackboard> Blackboard = nullptr;

	TWeakObjectPtr<UMovementMixer> MovementMixerWeakPtr = nullptr;
	Chaos::FCharacterGroundConstraintProxy* CharacterConstraintProxy = nullptr;
	Chaos::FConstPhysicsObjectHandle PhysicsObject = nullptr;
	Chaos::FPhysicsSolver* Solver = nullptr;
	UWorld* World = nullptr;

private:
	FMoverInputCmdContext InputCmd;
	bool bInputCmdOverridden = false;
};
