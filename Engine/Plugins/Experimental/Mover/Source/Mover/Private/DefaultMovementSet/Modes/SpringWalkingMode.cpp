// Copyright Epic Games, Inc. All Rights Reserved.

#include "DefaultMovementSet/Modes/SpringWalkingMode.h"
#include "DefaultMovementSet/Modes/SpringWalkingState.h"

#include "MoverComponent.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "Runtime/Engine/Internal/Animation/AnimationMath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpringWalkingMode)

void USpringWalkingMode::GenerateMove_Implementation(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep,
                                                   FProposedMove& OutProposedMove) const
{
	if (CommonLegacySettings.Get() == nullptr)
	{
		return;
	}

	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (DeltaSeconds <= 0.0f)
	{
		return;
	}
	
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();

	// Get input
	const FCharacterDefaultInputs* CharacterInputs = StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();

	// Need to hack around the fact that GenerateMove is const, but we want to mutate state data here for our spring
	FMoverTickStartData* MutableStartData = const_cast<FMoverTickStartData*>(&StartState);
	FMoverSpringState& SpringState = MutableStartData->SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverSpringState>();
	
	FVector DesiredVelocity = CharacterInputs->GetMoveInput_WorldSpace();
	float MaxMoveSpeed = CommonLegacySettings->MaxSpeed;

	// Subtract vertical component but keep same magnitude
	float DesiredVelMag = DesiredVelocity.Length();
	DesiredVelocity -= DesiredVelocity.ProjectOnTo(GetMoverComponent()->GetUpDirection());
	float DesiredVel2DSquaredLength = DesiredVelocity.SquaredLength(); 
	if (DesiredVel2DSquaredLength > 0.0f)
	{
		DesiredVelocity *= DesiredVelMag / FMath::Sqrt(DesiredVel2DSquaredLength); 
	}

	switch (CharacterInputs->GetMoveInputType())
	{
	case EMoveInputType::DirectionalIntent:
		{
			DesiredVelocity *= MaxMoveSpeed;
		}
		break;
	case EMoveInputType::Velocity:
		{
			// Clamp to max move speed
			DesiredVelocity = DesiredVelocity.GetClampedToMaxSize(MaxMoveSpeed);
		}
		break;
	case EMoveInputType::None:
	case EMoveInputType::Invalid:
	default:
		{
			UE_LOG(LogMover, Warning, TEXT("Unhandled MoveInputType %i in USpringWalkingMode"), CharacterInputs->GetMoveInputType());
			DesiredVelocity = FVector::ZeroVector;
		}
	break;
	}

	// Linear //
	FVector CurrentPosition = StartingSyncState->GetLocation_WorldSpace();
	FVector PrevPosition = CurrentPosition;

	AnimationMath::SpringCharacterUpdate(CurrentPosition, SpringState.CurrentVelocity, SpringState.CurrentAccel, DesiredVelocity, VelocitySmoothingTime, DeltaSeconds, VelocityDeadzoneThreshold);
	
	OutProposedMove.LinearVelocity = (CurrentPosition - PrevPosition) / DeltaSeconds;

	// Angular //
	FVector DesiredFacingDir = CharacterInputs->GetOrientationIntentDir_WorldSpace();
	DesiredFacingDir -= DesiredFacingDir.ProjectOnTo(GetMoverComponent()->GetUpDirection());
	if (DesiredFacingDir.IsNearlyZero())
	{
		OutProposedMove.AngularVelocity = FRotator::ZeroRotator;
		return;
	}

	DesiredFacingDir.Normalize();
	
	FQuat CurrentFacing = StartingSyncState->GetOrientation_WorldSpace().Quaternion();
	FQuat PrevFacing = CurrentFacing;
	
	FQuat DesiredFacing = FQuat::FindBetween(FVector::ForwardVector, DesiredFacingDir);
	AnimationMath::SimpleSpringDamperQuat(CurrentFacing, SpringState.CurrentAngularVelocity, DesiredFacing, FacingSmoothingTime, DeltaSeconds);

	// Calc angular velocity
	FQuat Diff = (PrevFacing.Inverse() * CurrentFacing);
	Diff.Normalize();
	Diff.EnforceShortestArcWith(FQuat::Identity);

	FRotator AngularVelocity = Diff.Rotator();
	AngularVelocity *= (1.0f / DeltaSeconds);
	OutProposedMove.AngularVelocity = AngularVelocity;
}


void USpringWalkingMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	Super::SimulationTick_Implementation(Params, OutputState);

	// We've already updated the spring state during GenerateMove, and just need to copy it into the output simulation state
	if (const FMoverSpringState* InSpringState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverSpringState>())
	{
		FMoverSpringState& OutputSpringState = OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverSpringState>();
		OutputSpringState = *InSpringState;
	}
}

