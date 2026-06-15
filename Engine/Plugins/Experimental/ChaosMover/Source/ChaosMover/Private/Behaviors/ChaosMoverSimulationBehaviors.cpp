// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/ChaosMoverSimulationBehaviors.h"

#include "ChaosMover/ChaosCompositeMovementMode.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/ChaosMovementMode.h"
#include "ChaosMover/Character/ChaosCharacterInputs.h"
#include "Character/ChaosCharacterSimUtils.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"

// ---------------------------------------------------------------------------
// FChaosCharacterDefaultInputBehavior
// ---------------------------------------------------------------------------

void FChaosCharacterDefaultInputBehavior::PreSimTick(FChaosMoverPreSimContext& Context, const UChaosMovementMode* Mode)
{
	FCharacterDefaultInputs* CharacterInputs =
		Context.InputData.InputCmd.InputCollection.FindMutableDataByType<FCharacterDefaultInputs>();
	if (!CharacterInputs)
	{
		return;
	}

	if (CharacterInputs->GetMoveInputType() == EMoveInputType::Invalid)
	{
		CharacterInputs->SetMoveInput(EMoveInputType::DirectionalIntent, FVector::ZeroVector);
	}

	if (!CharacterInputs->SuggestedMovementMode.IsNone())
	{
		if (UChaosMoverSimulation* Sim = Cast<UChaosMoverSimulation>(Context.Simulation))
		{
			Sim->QueueNextMovementMode(CharacterInputs->SuggestedMovementMode);
		}
		CharacterInputs->SuggestedMovementMode = NAME_None;
	}
}

// ---------------------------------------------------------------------------
// FChaosMovementSettingsOverrideBehavior
// ---------------------------------------------------------------------------

void FChaosMovementSettingsOverrideBehavior::PreSimTick(FChaosMoverPreSimContext& Context, const UChaosMovementMode* Mode)
{
	UChaosMoverSimulation* Sim = Cast<UChaosMoverSimulation>(Context.Simulation);
	if (!Sim)
	{
		return;
	}

	if (const FChaosMovementSettingsOverrides* Overrides =
			Context.InputData.InputCmd.InputCollection.FindDataByType<FChaosMovementSettingsOverrides>())
	{
		TWeakObjectPtr<UBaseMovementMode> ModePtr = !Overrides->ModeName.IsNone()
			? Sim->FindMovementModeByName_Mutable(Overrides->ModeName)
			: Sim->GetCurrentMovementMode_Mutable();

		if (IChaosMotionParametersInterface* MotionInterface =
				UE::ChaosMover::GetModeInterface<IChaosMotionParametersInterface>(ModePtr.Get()))
		{
			MotionInterface->OverrideMaxSpeed(Overrides->MaxSpeedOverride);
			MotionInterface->OverrideAcceleration(Overrides->AccelerationOverride);
		}
	}

	if (const FChaosMovementSettingsOverridesRemover* Remover =
			Context.InputData.InputCmd.InputCollection.FindDataByType<FChaosMovementSettingsOverridesRemover>())
	{
		TWeakObjectPtr<UBaseMovementMode> ModePtr = !Remover->ModeName.IsNone()
			? Sim->FindMovementModeByName_Mutable(Remover->ModeName)
			: Sim->GetCurrentMovementMode_Mutable();

		if (IChaosMotionParametersInterface* MotionInterface =
				UE::ChaosMover::GetModeInterface<IChaosMotionParametersInterface>(ModePtr.Get()))
		{
			MotionInterface->ClearMaxSpeedOverride();
			MotionInterface->ClearAccelerationOverride();
		}
	}
}

// ---------------------------------------------------------------------------
// FChaosCharacterFloorBehavior
// ---------------------------------------------------------------------------

void FChaosCharacterFloorBehavior::PreSimTick(FChaosMoverPreSimContext& Context, const UChaosMovementMode* Mode)
{
	IChaosCharacterFloorInterface* FloorInterface =
		UE::ChaosMover::GetModeInterface<IChaosCharacterFloorInterface>(const_cast<UChaosMovementMode*>(Mode));
	if (!FloorInterface)
	{
		return;
	}

	UE::ChaosMover::UpdateCurrentFloor(Context, *FloorInterface);
}

void FChaosCharacterFloorBehavior::PostSimTick(FChaosMoverPostSimContext& Context, const UChaosMovementMode* Mode)
{
	IChaosCharacterFloorInterface* FloorInterface =
		UE::ChaosMover::GetModeInterface<IChaosCharacterFloorInterface>(const_cast<UChaosMovementMode*>(Mode));
	if (!FloorInterface)
	{
		return;
	}

	UE::ChaosMover::ApplyGroundAndWaterResults(Context, FloorInterface);
}

// ---------------------------------------------------------------------------
// FChaosCharacterConstraintBehavior
// ---------------------------------------------------------------------------

void FChaosCharacterConstraintBehavior::PostSimTick(FChaosMoverPostSimContext& Context, const UChaosMovementMode* Mode)
{
	IChaosCharacterConstraintInterface* ConstraintInterface =
		UE::ChaosMover::GetModeInterface<IChaosCharacterConstraintInterface>(const_cast<UChaosMovementMode*>(Mode));
	if (!ConstraintInterface)
	{
		return;
	}

	UE::ChaosMover::ConfigureCharacterGroundConstraint(Context, ConstraintInterface);
}

// ---------------------------------------------------------------------------
// FChaosKinematicActuationBehavior
// ---------------------------------------------------------------------------

void FChaosKinematicActuationBehavior::PostSimTick(FChaosMoverPostSimContext& Context, const UChaosMovementMode* Mode)
{
	if (!UE::ChaosMover::GetModeInterface<IChaosKinematicActuationInterface>(const_cast<UChaosMovementMode*>(Mode)))
	{
		return;
	}

	UChaosMoverSimulation* ChaosSimulation = Cast<UChaosMoverSimulation>(Context.Simulation);
	if (!ChaosSimulation)
	{
		return;
	}

	const FMoverDefaultSyncState* PostSimSyncState =
		Context.OutputData.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!PostSimSyncState)
	{
		return;
	}

	if (!ChaosSimulation->IsControlledParticleKinematic())
	{
		ChaosSimulation->SetControlledParticleKinematic();
	}

	ChaosSimulation->SetActuationTargetTransform(PostSimSyncState->GetTransform_WorldSpace());
}
