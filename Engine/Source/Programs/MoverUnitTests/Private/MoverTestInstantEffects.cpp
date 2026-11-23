// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverTestInstantEffects.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverTestInstantEffects)

bool FTestContextAwareInstantEffect::ApplyMovementEffect(FApplyInstantMovementEffectParams& ApplyEffectParams)
{
	FMoverSyncState& OutputState = ApplyEffectParams.OutputState;
	++ApplyCallCount;
	bSawSimulationContext = ApplyEffectParams.SimContext.Simulation != nullptr
		&& ApplyEffectParams.SimContext.SimulationOwner != nullptr;

	if (const FMoverDefaultSyncState* StartSyncState = ApplyEffectParams.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
	{
		FMoverDefaultSyncState& OutputSyncState = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
		ApplyEffectParams.OutputState.MovementMode = ModeToForce;
		OutputSyncState.SetTransforms_WorldSpace(
			StartSyncState->GetLocation_WorldSpace(),
			StartSyncState->GetOrientation_WorldSpace(),
			OutputSyncState.GetVelocity_WorldSpace(),
			FVector::ZeroVector);
		return true;
	}

	return false;
}

FInstantMovementEffect* FTestContextAwareInstantEffect::Clone() const
{
	return new FTestContextAwareInstantEffect(*this);
}


PRAGMA_DISABLE_DEPRECATION_WARNINGS

bool FTestLegacyInstantEffect::ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState)
{
	++ApplyCallCount;
	return true;
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS
