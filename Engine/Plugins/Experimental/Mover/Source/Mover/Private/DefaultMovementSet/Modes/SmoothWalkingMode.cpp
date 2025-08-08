// Copyright Epic Games, Inc. All Rights Reserved.

#include "DefaultMovementSet/Modes/SmoothWalkingMode.h"
#include "DefaultMovementSet/Modes/SmoothWalkingState.h"

#include "MoverComponent.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "Animation/SpringMath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SmoothWalkingMode)

void USmoothWalkingMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	Super::SimulationTick_Implementation(Params, OutputState);

	// We've already updated the spring state during GenerateMove, and just need to copy it into the output simulation state
	if (const FSmoothWalkingState* InSpringState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FSmoothWalkingState>())
	{
		FSmoothWalkingState& OutputSpringState = OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FSmoothWalkingState>();
		OutputSpringState = *InSpringState;
	}
}

void USmoothWalkingMode::GenerateWalkMove(const FMoverTickStartData& StartState, float DeltaSeconds, const FVector& DesiredVelocity,
	const FQuat& DesiredFacing, FVector& InOutVelocity, FQuat& InOutFacing) const
{
	if (DeltaSeconds <= FLT_EPSILON)
	{
		return;
	}
	
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();

	FMoverTickStartData* MutableStartData = const_cast<FMoverTickStartData*>(&StartState);
	FSmoothWalkingState& SpringState = MutableStartData->SyncState.SyncStateCollection.FindOrAddMutableDataByType<FSmoothWalkingState>();

	bool bIsAccelerating = (1.1f * DesiredVelocity.SquaredLength()) > InOutVelocity.SquaredLength();
	float MaxAccelerationToUse =  bIsAccelerating ? TargetAcceleration : TargetDeceleration;

	float DesiredVelocityLengthSq = DesiredVelocity.SquaredLength();
	check(CommonLegacySettings);	// Should be already validated by this point by base class
	float MaxSpeed = CommonLegacySettings->MaxSpeed;

	if (TurningStrength > FLT_EPSILON)
	{
		// 'Friction' or Turning spring
		FVector TargetMoveDir = FVector::ZeroVector;
		if(DesiredVelocityLengthSq > UE_KINDA_SMALL_NUMBER)
		{
			TargetMoveDir = DesiredVelocity.GetSafeNormal();
		}
		else if(!InOutVelocity.IsNearlyZero())
		{
			TargetMoveDir = InOutVelocity.GetSafeNormal();
		}

		if (!TargetMoveDir.IsNearlyZero())
		{
			SpringMath::SimpleSpringDamper(InOutVelocity, SpringState.TurningAccel, TargetMoveDir * InOutVelocity.Length(), SpringMath::SpringStrengthToSmoothingTime(TurningStrength), DeltaSeconds);
			InOutVelocity = InOutVelocity.GetClampedToMaxSize(MaxSpeed);
		}
	}

	// Spring towards desired velocity using a velocity spring (which gives control over acceleration)

	// First we rotate the intermediate velocity towards target so that it doesn't lag in direction
	if(DesiredVelocityLengthSq > UE_KINDA_SMALL_NUMBER)
	{
		float VelIntLength = SpringState.IntermediateVelocity.Length();
		SpringState.IntermediateVelocity = (VelIntLength / FMath::Sqrt(DesiredVelocityLengthSq)) * DesiredVelocity;
	}

	// Now update the velocity spring
	FVector PreviousVelocity = InOutVelocity;
	SpringMath::VelocitySpringDamper(InOutVelocity, SpringState.Accel, SpringState.IntermediateVelocity, DesiredVelocity, MaxAccelerationToUse, VelocitySmoothingTime, DeltaSeconds);

	// Clamp accelerations and velocities
	FVector ActualAccel = (InOutVelocity - PreviousVelocity) / DeltaSeconds;

	float AccelClamp = MaxAccelerationToUse;
	if(VelocitySmoothingTime > 0.0f)
	{
		AccelClamp *= 1.2f; // add a small buffer to allow spring to catch up to target
	}

	ActualAccel = ActualAccel.GetClampedToMaxSize(AccelClamp);
	InOutVelocity = PreviousVelocity + (ActualAccel * DeltaSeconds);
	InOutVelocity = InOutVelocity.GetClampedToMaxSize(MaxSpeed);

	// Angular / Facing //
	// We use a simple spring
	SpringMath::SimpleSpringDamperQuat(InOutFacing, SpringState.CurrentAngularVelocity, DesiredFacing, FacingSmoothingTime, DeltaSeconds);
}


