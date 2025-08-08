// Copyright Epic Games, Inc. All Rights Reserved.

#include "DefaultMovementSet/Modes/SimpleSpringWalkingMode.h"
#include "DefaultMovementSet/Modes/SimpleSpringState.h"

#include "MoverComponent.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "Animation/SpringMath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimpleSpringWalkingMode)

void USimpleSpringWalkingMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	Super::SimulationTick_Implementation(Params, OutputState);

	// We've already updated the spring state during GenerateMove, and just need to copy it into the output simulation state
	if (const FSimpleSpringState* InSpringState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FSimpleSpringState>())
	{
		FSimpleSpringState& OutputSpringState = OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FSimpleSpringState>();
		OutputSpringState = *InSpringState;
	}
}

void USimpleSpringWalkingMode::GenerateWalkMove(const FMoverTickStartData& StartState, float DeltaSeconds, const FVector& DesiredVelocity,
	const FQuat& DesiredFacing, FVector& OutVelocity, FQuat& OutFacing) const
{
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	FVector CurrentPosition = StartingSyncState->GetLocation_WorldSpace();
	FVector PrevPosition = CurrentPosition;

	FMoverTickStartData* MutableStartData = const_cast<FMoverTickStartData*>(&StartState);
	FSimpleSpringState& SpringState = MutableStartData->SyncState.SyncStateCollection.FindOrAddMutableDataByType<FSimpleSpringState>();

	// Linear //
	SpringMath::SpringCharacterUpdate(CurrentPosition, SpringState.CurrentVelocity, SpringState.CurrentAccel, DesiredVelocity, VelocitySmoothingTime, DeltaSeconds, VelocityDeadzoneThreshold);
	OutVelocity = (CurrentPosition - PrevPosition) / DeltaSeconds;

	// Angular //
	OutFacing = StartingSyncState->GetOrientation_WorldSpace().Quaternion();
	SpringMath::SimpleSpringDamperQuat(OutFacing, SpringState.CurrentAngularVelocity, DesiredFacing, FacingSmoothingTime, DeltaSeconds);
}

