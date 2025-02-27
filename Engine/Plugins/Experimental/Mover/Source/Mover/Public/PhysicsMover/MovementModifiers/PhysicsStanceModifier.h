// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MoverComponent.h"
#include "DefaultMovementSet/MovementModifiers/StanceModifier.h"
#include "Components/SceneComponent.h"
#include "PhysicsMover/PhysicsMoverSimulationTypes.h"

#include "PhysicsStanceModifier.generated.h"

/**
 * Physics specialized version of FStanceModifier
 */
USTRUCT(BlueprintType)
struct MOVER_API FPhysicsStanceModifier : public FStanceModifier
{
	GENERATED_BODY()

	// @return newly allocated copy of this FMovementModifier. Must be overridden by child classes
	virtual FMovementModifierBase* Clone() const override;

	virtual void NetSerialize(FArchive& Ar) override;

	virtual UScriptStruct* GetScriptStruct() const override;

	virtual FString ToSimpleString() const override;

	virtual void AddReferencedObjects(class FReferenceCollector& Collector) override;

	virtual bool CanExpand_Internal(UMoverComponent* MoverComp, USceneComponent* UpdatedComponent, const FMoverSyncState& InSyncState) const;

	static void OnPostSimulationTick(const FStanceModifier* Modifier, UMoverComponent* MoverComp, UPrimitiveComponent* UpdatedPrimitive,  bool bIsCrouching, bool& bPostProcessed, OUT bool& bStanceChanged);

	virtual void OnStart(UMoverComponent* MoverComp, const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState) override;

	virtual void OnEnd(UMoverComponent* MoverComp, const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState) override;

protected:
	// Modifies the Capsule Location by updating the target height of the movement modes
	virtual void AdjustCapsule(UMoverComponent* MoverComp, float OldHalfHeight, float NewHalfHeight, float NewEyeHeight) override;

	template <class T>
	void UpdateTargetHeight(UMoverComponent* MoverComp, float OldHalfHeight, float NewHalfHeight)
	{
		if (T* MovementMode = MoverComp->FindMode_Mutable<T>())
		{
			if (MovementMode->template Implements<UPhysicsCharacterMovementModeInterface>())
			{
				float TargetHeight = MovementMode->GetTargetHeight();
				MovementMode->SetTargetHeightOverride(TargetHeight + (NewHalfHeight - OldHalfHeight));
			}
		}
	}
};