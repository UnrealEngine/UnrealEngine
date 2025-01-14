// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Backends/MoverNetworkPhysicsLiaisonBase.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsMover/PhysicsMoverSimulationTypes.h"
#include "PhysicsMover/PathedMovement/PathedMovementTypes.h"

#include "MoverPathedPhysicsLiaison.generated.h"

class UPathedPhysicsMovementMode;
class UPathedPhysicsMoverComponent;
/**
 * Liaison that works with path-following movement modes.
 * Establishes a joint constraint between the actual component to update and wherever it should be along the path.
 * This allows the platform's velocity and rotation to be affected by physics as it moves along the path, and the joint pulls it back where it should be (think spring).
 * Only compatible with UPathedPhysicsMovementModes, which are responsible for dictating how "loose" the joint between the platform and its ideal position is.
 */
UCLASS(Within = PathedPhysicsMoverComponent)
class MOVER_API UMoverPathedPhysicsLiaisonComponent : public UMoverNetworkPhysicsLiaisonComponentBase
{
	GENERATED_BODY()

public:
	UMoverPathedPhysicsLiaisonComponent();

	virtual void InitializeComponent() override;
	virtual bool HasValidPhysicsState() const override;
	virtual void OnCreatePhysicsState() override;
	virtual void OnDestroyPhysicsState() override;
	
	virtual void ConsumeOutput_External(const FPhysicsMoverAsyncOutput& Output, const double OutputTimeInSeconds) override;
	virtual void PostPhysicsUpdate_External() override;

	const FTransform& GetPathOrigin() const { return Inputs_External.PathOrigin; }
	void SetPathOrigin(const FTransform& NewPathOrigin);

	bool IsInReverse() const { return Inputs_External.bIsInReverse; }
	void SetPlaybackDirection (bool bPlayForward);
	
	bool IsMoving() const { return Inputs_External.IsMoving(); }
	void SetIsMoving(bool bShouldMove, float StartDelay = 0.f);

	bool IsJointEnabled() const { return Inputs_External.bIsJointEnabled; }

	EPathedPhysicsPlaybackBehavior GetPlaybackBehavior() const { return Inputs_External.PlaybackBehavior; }
	void SetPlaybackBehavior(EPathedPhysicsPlaybackBehavior PlaybackBehavior);

	UPathedPhysicsMoverComponent& GetPathedMoverComp() const;
	
protected:
	virtual void HandleComponentPhysicsStateChanged(UPrimitiveComponent* ChangedComponent, EComponentPhysicsStateChange StateChange) override;

	virtual void PerformProduceInput_External(float DeltaTime, OUT FPhysicsMoverAsyncInput& Input) override;
	virtual bool CanProcessInputs_Internal(const FPhysicsMoverAsyncInput& Input) const override;
	virtual void PerformProcessInputs_Internal(int32 PhysicsStep, float DeltaTime, const FPhysicsMoverAsyncInput& Input) const override;
	virtual bool CanSimulate_Internal(const FPhysicsMoverSimulationTickParams& TickParams, const FPhysicsMoverAsyncInput& Input) const override;
	virtual void PerformPreSimulate_Internal(const FPhysicsMoverSimulationTickParams& TickParams, const FPhysicsMoverAsyncInput& Input, FPhysicsMoverAsyncOutput& Output) const override;

	virtual void ApplyPathModeConfig(const UPathedPhysicsMovementMode& PathedMode);
	
	Chaos::FJointConstraint* GetJointConstraint() const;
	
	void CreateTargetJoint();
	void DestroyTargetJoint();
	
protected:
	FPhysicsUserData PhysicsUserData;
	FConstraintInstance ConstraintInstance;
	FPhysicsConstraintHandle ConstraintHandle;

private:
	UFUNCTION()
	void HandleMovementModeChanged(const FName& OldModeName, const FName& NewModeName);
	void HandleIsUsingJointChanged(bool bIsUsingJoint);
	
	FMutablePathedMovementProperties Inputs_External;

	FTimerHandle DelayedStartTimerHandle;
};
