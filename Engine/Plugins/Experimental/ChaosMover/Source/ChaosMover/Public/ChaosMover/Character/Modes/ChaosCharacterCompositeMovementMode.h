// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ChaosMover/ChaosCompositeMovementMode.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/Character/Settings/SharedChaosCharacterMovementSettings.h"
#include "ChaosCharacterCompositeMovementMode.generated.h"

#define UE_API CHAOSMOVER_API

/**
 * UChaosCharacterCompositeMovementMode: extends UChaosCompositeMovementMode
 * with participation in the Chaos character ground constraint system.
 *
 * This class implements IChaosCharacterMovementModeInterface and
 * IChaosCharacterConstraintMovementModeInterface entirely by delegating to the assigned
 * MoveExecutor. The executor is required to implement both interfaces — this is validated
 * at registration time via ensureMsgf and also enforced during editor validation via
 * IsDataValid.
 *
 * This design means all character constraint parameters (target height, query radius,
 * force limits, floor query logic, etc.) are owned by the executor, and the mode itself
 * carries no character-specific state.
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosCharacterCompositeMovementMode
	: public UChaosCompositeMovementMode
	, public IChaosCharacterMovementModeInterface
	, public IChaosCharacterConstraintMovementModeInterface
{
	GENERATED_BODY()

public:
	UE_API UChaosCharacterCompositeMovementMode(const FObjectInitializer& ObjectInitializer);

	// UBaseMovementMode overrides — cache and validate executor interface pointers
	UE_API virtual void OnRegistered(const FName ModeName, const FMoverSimContext& SimContext) override;
	UE_API virtual void OnUnregistered(const FMoverSimContext& SimContext) override;

#if WITH_EDITOR
	UE_API virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif

	// IChaosCharacterMovementModeInterface — fully delegated to MoveExecutor
	virtual float GetTargetHeight() const override;
	virtual float GetGroundQueryRadius() const override;
	virtual float GetMaxWalkSlopeCosine() const override;
	virtual bool ShouldCharacterRemainUpright() const override;
	virtual float GetMaxSpeed() const override;
	virtual void OverrideMaxSpeed(float Value) override;
	virtual void ClearMaxSpeedOverride() override;
	virtual float GetAcceleration() const override;
	virtual void OverrideAcceleration(float Value) override;
	virtual void ClearAccelerationOverride() override;
	virtual void UpdateCurrentFloor(const FMoverTimeStep& TimeStep) const override;

	// IChaosCharacterConstraintMovementModeInterface — fully delegated to MoveExecutor
	// GetTargetHeight() is shared with IChaosCharacterMovementModeInterface above
	virtual bool ShouldEnableConstraint() const override;
	virtual void UpdateConstraintSettings(Chaos::FCharacterGroundConstraintSettings& ConstraintSettings) const override;

private:
	// Cached interface pointers into MoveExecutor, populated in OnRegistered.
	// Raw pointers are safe here: MoveExecutor is a UPROPERTY-tracked UObject owned by
	// this mode, guaranteed to outlive these pointers within our registration lifetime.
	IChaosCharacterMovementModeInterface* CachedCharacterInterface = nullptr;
	IChaosCharacterConstraintMovementModeInterface* CachedConstraintInterface = nullptr;
};

#undef UE_API
