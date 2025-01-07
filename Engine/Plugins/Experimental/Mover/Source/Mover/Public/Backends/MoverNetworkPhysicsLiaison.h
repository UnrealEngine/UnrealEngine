// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Character/CharacterGroundConstraint.h"
#include "Chaos/GeometryParticlesfwd.h"
#include "Backends/MoverNetworkPhysicsLiaisonBase.h"
#include "PhysicsMover/PhysicsMoverSimulationTypes.h"
#include "MoverNetworkPhysicsLiaison.generated.h"

class UCommonLegacyMovementSettings;

//@todo DanH: Rename to UMoverCharacterPhysicsLiaisonComponent
//////////////////////////////////////////////////////////////////////////
// UMoverNetworkPhysicsLiaisonComponent

/**
 * MoverNetworkPhysicsLiaisonComponent: This component acts as a middleman between an actor's Mover component and the chaos physics network prediction system.
 * This class is set on a Mover component as the "back end".
 */
UCLASS()
class MOVER_API UMoverNetworkPhysicsLiaisonComponent : public UMoverNetworkPhysicsLiaisonComponentBase
{
	GENERATED_BODY()

public:
	UMoverNetworkPhysicsLiaisonComponent();

	// UObject interface
	virtual void OnRegister() override;
	virtual bool HasValidPhysicsState() const override;
	virtual void OnCreatePhysicsState() override;
	virtual void OnDestroyPhysicsState() override;

#if WITH_EDITOR
	virtual EDataValidationResult ValidateData(FDataValidationContext& Context, const UMoverComponent& ValidationMoverComp) const override;
#endif
	
	virtual void ConsumeOutput_External(const FPhysicsMoverAsyncOutput& Output, const double OutputTimeInSeconds) override;
	virtual void PostPhysicsUpdate_External() override;
	virtual void OnContactModification_Internal(const FPhysicsMoverAsyncInput& Input, Chaos::FCollisionContactModifier& Modifier) const override;

protected:
	virtual bool HasValidState() const override;

	virtual bool CanProcessInputs_Internal(const FPhysicsMoverAsyncInput& Input) const override;
	virtual void PerformProcessInputs_Internal(int32 PhysicsStep, float DeltaTime, const FPhysicsMoverAsyncInput& Input) const override;
	virtual bool CanSimulate_Internal(const FPhysicsMoverSimulationTickParams& TickParams, const FPhysicsMoverAsyncInput& Input) const override;
	virtual void PerformPreSimulate_Internal(const FPhysicsMoverSimulationTickParams& TickParams, const FPhysicsMoverAsyncInput& Input, FPhysicsMoverAsyncOutput& Output) const override;
	virtual Chaos::FPhysicsObject* GetControlledPhysicsObject() const override;
	virtual void HandleComponentPhysicsStateChanged(UPrimitiveComponent* ChangedComponent, EComponentPhysicsStateChange StateChange) override;
	
	void DestroyConstraint();
	void SetupConstraint();

	void UpdateConstraintSettings();
	
	TUniquePtr<Chaos::FCharacterGroundConstraint> Constraint;
	TObjectPtr<UCommonLegacyMovementSettings> CommonMovementSettings;
};