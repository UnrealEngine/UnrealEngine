// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MoverSimulation.h"
#include "MovementModeStateMachine.h"
#include "MoverTestObjectSimulation.generated.h"

/**
 * Test simulation subclass used with MoverTestObject.
 * Follows the same Init/Uninit pattern as UKinematicActorSimulation.
 */
UCLASS(MinimalAPI)
class UMoverTestObjectSimulation : public UMoverSimulation
{
	GENERATED_BODY()

public:
	struct FInitParams;

	UMoverTestObjectSimulation();
	virtual void BeginDestroy() override;

	void Init(const FInitParams& InInitParams);
	void Uninit();

	/** Set up the initial sync/aux state from the init params. Mirrors UKinematicActorSimulation::InitializeSimulationState. */
	void InitializeSimulationState(FMoverSyncState& OutSync, FMoverAuxStateContext& OutAux);

	/** Queue a movement mode change through the ModeFSM. */
	virtual void QueueNextMode(FModeChangeParams ModeChangeParams) override;

	/** Queue a movement modifier through the ModeFSM. */
	virtual FMovementModifierHandle QueueMovementModifier(TSharedPtr<FMovementModifierBase> Modifier) override;

	/** Cancel a movement modifier through the ModeFSM. */
	virtual void CancelModifierFromHandle(FMovementModifierHandle ModifierHandle) override;

	/** Check and cancel movement features by tag through the ModeFSM. Mirrors UKinematicActorSimulation. */
	virtual bool HasFeaturesWithTag(FGameplayTag TagToMatch, bool bRequireExactMatch) const override;
	virtual void CancelFeaturesWithTag(FGameplayTag TagToCancel, bool bRequireExactMatch = false) override;

	/** If true, the simulation only accepts modifier logic that supports async execution, the way one ticking off the game thread would. */
	bool bRequireAsyncModifierLogic = false;

	/**
	 * Handed out with the next drain of queued cancellations, as if the game thread cancelled them after the activations were drained
	 * but before the cancellations were.
	 */
	TArray<FMoverInstanceHandle> CancellationsToInjectOnNextDrain;

	virtual TArray<FMoverInstanceHandle> ConsumeQueuedInstancedModifierCancellations() override;

	struct FInitParams
	{
		UWorld* World = nullptr;
		TObjectPtr<UObject> SimulationOwner = nullptr;
		FVector InitialLocation = FVector::ZeroVector;
		FRotator InitialRotation = FRotator::ZeroRotator;
		FVector InitialVelocity = FVector::ZeroVector;
		TMap<FName, TObjectPtr<UBaseMovementMode>> ModesToRegister;
		TArray<TObjectPtr<UBaseMovementModeTransition>> GlobalTransitionsToRegister;
		FName StartingMovementMode = NAME_None;
	};

protected:
	/** Run one simulation tick. Mirrors UKinematicActorSimulation::DoSimulationTick. */
	virtual void DoSimulationTick(const FMoverTimeStep& InTimeStep, const FMoverTickStartData& StartData, FMoverTickEndData& EndData) override;
	virtual bool CanRunModifierLogic(const UMovementModifierLogic& Logic) const override;

	void RegisterMovementModes(const TMap<FName, TObjectPtr<UBaseMovementMode>>& ModeMap, FName StartingModeName);

	FInitParams InitParams;

	/** Last tick's output movement mode, used to seed the next frame. */
	FName LastMovementMode = NAME_None;

	UPROPERTY()
	TObjectPtr<UMovementModeStateMachine> ModeFSM;
};

