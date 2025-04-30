// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Backends/MoverBackendLiaison.h"
#include "Chaos/Character/CharacterGroundConstraint.h"
#include "Chaos/Declares.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "Components/ActorComponent.h"

#include "ChaosMoverBackend.generated.h"

class UMoverComponent;
class UNetworkPhysicsComponent;

namespace Chaos
{
	class FCharacterGroundConstraint;
	class FCharacterGroundConstraintProxy;

	class FJointConstraint;
	class FJointConstraintPhysicsProxy;
}

UCLASS(Within = MoverComponent)
class CHAOSMOVER_API UChaosMoverBackendComponent : public UActorComponent, public IMoverBackendLiaisonInterface
{
	GENERATED_BODY()

public:
	UChaosMoverBackendComponent();

	virtual void InitializeComponent() override;
	virtual void UninitializeComponent() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	virtual bool IsAsync() const override { return true; }

	// Unused IMoverBackendLiaisonInterface API
	virtual float GetCurrentSimTimeMs()
	{
		return 0.0f;
	}
	virtual int32 GetCurrentSimFrame()
	{
		return 0;
	}

	virtual void ProduceInputData(int32 PhysicsStep, int32 NumSteps, double DeltaTimeInSeconds, int32 NetworkPhysicsTickOffset, UE::ChaosMover::FSimulationInputData& InputData);
	virtual void ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData);
	virtual void FinalizeFrame(double ResultsTimeInSeconds);

	UChaosMoverSimulation* GetSimulation()
	{
		return Simulation;
	}

	const UChaosMoverSimulation* GetSimulation() const
	{
		return Simulation;
	}

protected:
	virtual void InitSimulation();
	virtual void DeinitSimulation();
	virtual void CreatePhysics();
	virtual void DestroyPhysics();
	void CreateCharacterGroundConstraint();
	void DestroyCharacterGroundConstraint();
	void CreatePathTargetConstraint();
	void DestroyPathTargetConstraint();

	virtual void GenerateInput(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData);

	/**
	 * Flushes the queue of movement mode change events, which causes all movement mode change callbacks to be called
	 */
	void FlushModeChangeEvents();

	UMoverComponent& GetMoverComponent() const;
	Chaos::FPhysicsSolver* GetPhysicsSolver() const;
	Chaos::FPhysicsObject* GetPhysicsObject() const;
	Chaos::FPBDRigidParticle* GetControlledParticle() const;
	FMoverTimeStep GetMoverTimeStep(double DeltaTimeInSeconds, int32 NetworkPhysicsTickOffset) const;

	UFUNCTION()
	virtual void HandleUpdatedComponentPhysicsStateChanged(UPrimitiveComponent* ChangedComponent, EComponentPhysicsStateChange StateChange);

	UFUNCTION()
	void HandleOwningPawnControllerChanged_Server(APawn* OwnerPawn, AController* OldController, AController* NewController);

	UPROPERTY(Transient)
	TObjectPtr<UNetworkPhysicsComponent> NetworkPhysicsComponent;

	UPROPERTY(Transient)
	TObjectPtr<UNullMovementMode> NullMovementMode;

	UPROPERTY(Transient)
	TObjectPtr<UImmediateMovementModeTransition> ImmediateModeTransition;

	UPROPERTY(Transient)
	TObjectPtr<UChaosMoverSimulation> Simulation;

	UE::Mover::FSimulationOutputRecord SimOutputRecord;

	// Character ground constraint, for moving on ground like characters
	TUniquePtr<Chaos::FCharacterGroundConstraint> CharacterGroundConstraint;

	// Path target constraint, for moving along a path
	FPhysicsConstraintHandle PathTargetConstraintHandle;
	FConstraintInstance PathTargetConstraintInstance;
	FPhysicsUserData PathTargetConstraintPhysicsUserData;

	bool bIsUsingAsyncPhysics = false;
	bool bWantsDestroySim = false;
	bool bWantsCreateSim = false;
};