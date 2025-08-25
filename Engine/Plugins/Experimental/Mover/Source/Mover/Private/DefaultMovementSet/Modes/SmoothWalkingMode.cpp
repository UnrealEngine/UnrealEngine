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
	if (!ensure(StartingSyncState))
	{
		return;
	}

	FMoverTickStartData* MutableStartData = const_cast<FMoverTickStartData*>(&StartState);
	
	// Find or add a FSmoothWalkingState to the SyncState
	bool bSmoothWalkingStateAdded = false;
	FSmoothWalkingState& SpringState = MutableStartData->SyncState.SyncStateCollection.FindOrAddMutableDataByType<FSmoothWalkingState>(bSmoothWalkingStateAdded);

	// If the state was not there already we need to initialize some of the intermediate state to whatever we have as the current state to avoid 
	// a discontinuity. Unfortunately there is no way currently to initialize the angular velocities or accelerations right now as these are not 
	// carried between movement modes in FMoverDefaultSyncState.
	if (bSmoothWalkingStateAdded)
	{
		SpringState.IntermediateFacing = InOutFacing;
		SpringState.IntermediateVelocity = InOutVelocity;
	}

	// Rotate the intermediate velocity towards the target direction using the TurningStrength
	if (TurningStrength > 0.0f)
	{
		if (!DesiredVelocity.IsNearlyZero())
		{
			FMath::ExponentialSmoothingApprox(
				SpringState.IntermediateVelocity,
				DesiredVelocity.GetSafeNormal() * SpringState.IntermediateVelocity.Length(),
				DeltaSeconds,
				SpringMath::SpringStrengthToSmoothingTime(TurningStrength));
		}
	}

	// Check if we are acceleration or decelerating and work out how much lateral vs directional acceleration to apply. Note that even when the
	// DirectionalAccelerationFactor is high Deceleration is always applied laterally. This is similar to how the default walking mode behaves.
	const bool bIsAccelerating = (1.01f * DesiredVelocity.SquaredLength()) > InOutVelocity.SquaredLength();
	const float LateralAccelerationMagnitude =  bIsAccelerating ? (1.0f - DirectionalAccelerationFactor) * Acceleration : Deceleration;
	const float DirectionalAccelerationMagnitude = bIsAccelerating ? DirectionalAccelerationFactor * Acceleration : 0.0f;

	// Record the previous velocity
	const FVector PreviousVelocity = SpringState.IntermediateVelocity;
	
	// Compute the desired difference in velocity
	const FVector VelocityDifference = DesiredVelocity - SpringState.IntermediateVelocity;

	// Compute the lateral acceleration moving directly toward the desired velocity
	const FVector LateralAccelerationVector = VelocityDifference.GetSafeNormal() * FMath::Min(LateralAccelerationMagnitude, VelocityDifference.Length() / DeltaSeconds);

	// Compute the directional acceleration moving in the desired direction. This emulates how acceleration is applied in the default movement mode.
	const FVector DirectionalAccelerationVector = DesiredVelocity.GetSafeNormal() * DirectionalAccelerationMagnitude;

	// Find the combined desired acceleration as the addition of the two previous accelerations
	const FVector DesiredAcceleration = LateralAccelerationVector + DirectionalAccelerationVector;

	// Integrate the desired acceleration to estimate the next velocity, and future velocity to track. Here we don't want to over-shoot the desired
	// velocity target so we just snap to that if we are within enough distance.
	// 
	// We then clamp this velocity to make it no larger than the previous intermediate velocity or the total desired velocity this stops the 
	// DirectionalAcceleration adding velocity to the system and infinitely speeding up the character
	FVector NextVelocity = VelocityDifference.Length() > DesiredAcceleration.Length() * DeltaSeconds ?
		SpringState.IntermediateVelocity + DesiredAcceleration * DeltaSeconds : DesiredVelocity;

	NextVelocity = NextVelocity.GetClampedToMaxSize(FMath::Max(PreviousVelocity.Length(), DesiredVelocity.Length()));

	// Compute the smoothing time based on acceleration or deceleration
	const float VelocitySmoothingTime = bIsAccelerating ? AccelerationSmoothingTime : DecelerationSmoothingTime;

	// Compute the smoothing compensation based on acceleration or deceleration
	const float VelocitySmoothingCompensation = bIsAccelerating ? AccelerationSmoothingCompensation : DecelerationSmoothingCompensation;

	// Get the lag associated with the current velocity smoothing time and perform the same process to estimate the velocity we need to track to
	// avoid lagging behind
	const float LagSeconds =  DeltaSeconds + VelocitySmoothingCompensation * SpringMath::HalfLifeToLag(SpringMath::SpringSmoothingTimeToHalfLife(VelocitySmoothingTime));

	FVector TrackVelocity =
		VelocityDifference.Length() > DesiredAcceleration.Length() * LagSeconds ?
		SpringState.IntermediateVelocity + DesiredAcceleration * LagSeconds : DesiredVelocity;

	TrackVelocity = TrackVelocity.GetClampedToMaxSize(FMath::Max(PreviousVelocity.Length(), DesiredVelocity.Length()));

	// Apply the smoothing to the track velocity - effectively tracking the intermediate velocity at the appropriate time in the future
	SpringMath::SimpleSpringDamper(InOutVelocity, SpringState.SpringAcceleration, TrackVelocity, VelocitySmoothingTime, DeltaSeconds);

	// Snap the velocity to the desired velocity based on the dead-zone
	if ((DesiredVelocity - InOutVelocity).SquaredLength() < FMath::Square(VelocityDeadzoneThreshold))
	{
		// We reached our target
		InOutVelocity = DesiredVelocity;
	
		// If we've reached our target then also snap the acceleration to zero once it is close enough
		if (SpringState.SpringAcceleration.SquaredLength() < FMath::Square(AccelerationDeadzoneThreshold))
		{
			SpringState.SpringAcceleration = FVector::ZeroVector;
		}
	}

	// Update the intermediate velocity
	SpringState.IntermediateVelocity = NextVelocity;

	// For controlling the facing direction we use either a spring or a double spring
	if (bSmoothFacingWithDoubleSpring)
	{
		SpringMath::SimpleSpringDamperQuat(SpringState.IntermediateFacing, SpringState.IntermediateAngularVelocity, DesiredFacing, FacingSmoothingTime / 2.0f, DeltaSeconds);
		SpringMath::SimpleSpringDamperQuat(InOutFacing, SpringState.CurrentAngularVelocity, SpringState.IntermediateFacing, FacingSmoothingTime / 2.0f, DeltaSeconds);
	}
	else
	{
		SpringState.IntermediateFacing = DesiredFacing;
		SpringState.IntermediateAngularVelocity = SpringState.CurrentAngularVelocity;
		SpringMath::SimpleSpringDamperQuat(InOutFacing, SpringState.CurrentAngularVelocity, DesiredFacing, FacingSmoothingTime, DeltaSeconds);
	}

	// Snap the facing to the desired facing based on the dead-zone
	if (DesiredFacing.AngularDistance(InOutFacing) < FMath::DegreesToRadians(FacingDeadzoneThreshold))
	{
		// We reached our target
		InOutFacing = DesiredFacing;
		SpringState.IntermediateFacing = DesiredFacing;

		// If we've reached our target then also snap the angular velocity to zero once it is close enough
		if (SpringState.CurrentAngularVelocity.SquaredLength() < FMath::Square(FMath::DegreesToRadians(AngularVelocityDeadzoneThreshold)))
		{
			SpringState.CurrentAngularVelocity = FVector::ZeroVector;
			SpringState.IntermediateAngularVelocity = FVector::ZeroVector;
		}
	}
}


