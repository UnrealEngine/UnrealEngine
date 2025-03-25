// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Backends/MoverBackendLiaison.h"
#include "Chaos/Declares.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "Components/ActorComponent.h"

#include "ChaosMoverBackend.generated.h"

namespace UE::ChaosMover
{
	class FSimulation;
}

class UMoverComponent;
class UNetworkPhysicsComponent;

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

	void ApplyNetInputData(const FMoverInputCmdContext& InNetInputCmd);
	void BuildNetInputData(FMoverInputCmdContext& OutNetInputCmd) const;
	void ApplyNetStateData(const FMoverSyncState& InNetSyncState);
	void BuildNetStateData(FMoverSyncState& OutNetSyncState) const;
	void RegisterSimulation() const;

protected:
	virtual TSharedPtr<UE::ChaosMover::FSimulation> CreateSimulation();
	virtual void InitSimulation();
	void InitSimulationStateMachine();
	virtual void GenerateInput(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData);
	/**
	 * Flushes the queue of movement mode change events, which causes all movement mode change callbacks to be called
	 */
	void FlushModeChangeEvents();

	UMoverComponent& GetMoverComponent() const;
	Chaos::FPhysicsSolver* GetPhysicsSolver() const;
	Chaos::FPBDRigidParticle* GetControlledParticle() const;
	FMoverTimeStep GetMoverTimeStep(double DeltaTimeInSeconds, int32 NetworkPhysicsTickOffset) const;

	UFUNCTION()
	virtual void HandleUpdatedComponentPhysicsStateChanged(UPrimitiveComponent* ChangedComponent, EComponentPhysicsStateChange StateChange);

	UFUNCTION()
	void HandleOwningPawnControllerChanged_Server(APawn* OwnerPawn, AController* OldController, AController* NewController);

	UPROPERTY(Transient)
	TObjectPtr<UNetworkPhysicsComponent> NetworkPhysicsComponent;

	TSharedPtr<UE::ChaosMover::FSimulation> Simulation;
	UE::Mover::FSimulationOutputRecord SimOutputRecord;
	bool bIsUsingAsyncPhysics = false;
	bool bIsInputProducer = true;

	UPROPERTY(Transient)
	TObjectPtr<UMoverBlackboard> MoverBlackboard_Async;

	UPROPERTY(Transient)
	TObjectPtr<UMovementMixer> MovementMixer_Async;
};