// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovementBases/FollowPathMode.h"
#include "MoveLibrary/MovementUtils.h"
#include "MoverComponent.h"
#include "DrawDebugHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FollowPathMode)




UFollowPathMode::UFollowPathMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UFollowPathMode::GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const
{
	// TODO: Rework to maintain the split between generating and executing moves
}

void UFollowPathMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	const FMoverTickStartData& StartState = Params.StartState;
	USceneComponent* UpdatedComponent = UMovementUtils::GetMovingComponentSet(Params.SimContext).UpdatedComponent.Get();

	const FMoverDefaultSyncState* StartingMoveState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FFollowPathState* StartingPathState		= StartState.SyncState.SyncStateCollection.FindDataByType<FFollowPathState>();

	FMoverDefaultSyncState& OutputMoveState = OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	FFollowPathState& OutputPathState		= OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FFollowPathState>();

	FVector StartingLocation = StartingMoveState->GetLocation_WorldSpace();
	FRotator StartingRotation = StartingMoveState->GetOrientation_WorldSpace();

	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;

	// If we don't already have a valid pathing state, we need to initialize 
	if (!StartingPathState || !StartingPathState->HasValidPathState())
	{
		// Indicates we haven't started pathing yet. Finalize control points and capture origins
		OutputPathState.BaseLocation = UpdatedComponent->GetComponentLocation();
		OutputPathState.BaseRotation = UpdatedComponent->GetComponentQuat();
		OutputPathState.CurrentPathPos = 0.f;
		OutputPathState.CurrentDirectionMod = 1.f;
		OutputPathState.SpinAngles = FVector::ZeroVector;

		if (ControlPoints.Num() > 0)
		{
			StartingLocation = ResolveControlPointPosition(ControlPoints[0], OutputPathState.BaseLocation, OutputPathState.BaseRotation);
		}
		else
		{
			StartingLocation = UpdatedComponent->GetComponentLocation();
		}

		// Move the component to the first path location
		FHitResult IgnoredHit(1.f);
		UpdatedComponent->MoveComponent(StartingLocation - OutputPathState.BaseLocation, UpdatedComponent->GetComponentRotation(), false, &IgnoredHit);
	}

	// Advance the spin. Angles are wrapped so they never grow unbounded.
	OutputPathState.SpinAngles.X = FMath::Fmod(OutputPathState.SpinAngles.X + SpinX.DegreesPerSecond * DeltaSeconds, 360.f);
	OutputPathState.SpinAngles.Y = FMath::Fmod(OutputPathState.SpinAngles.Y + SpinY.DegreesPerSecond * DeltaSeconds, 360.f);
	OutputPathState.SpinAngles.Z = FMath::Fmod(OutputPathState.SpinAngles.Z + SpinZ.DegreesPerSecond * DeltaSeconds, 360.f);

	float RemainingSecs = DeltaSeconds;

	while (RemainingSecs > 0.f)
	{
		float StepSecs = RemainingSecs;
		RemainingSecs -= StepSecs;

		// Compute new time lerp alpha based on how far we moved	
		float DurationPctRemainder = 0.f;
		bool bStopped = false;
		float NewDirectionMod = OutputPathState.CurrentDirectionMod;

		OutputPathState.CurrentPathPos = CalculateNewPathPct(OutputPathState.CurrentPathPos, OutputPathState.CurrentDirectionMod, DeltaSeconds, /* out */ bStopped, /* out */ DurationPctRemainder, /* out */  NewDirectionMod);

		OutputPathState.CurrentDirectionMod = NewDirectionMod;

		// Apply any remaining time
		if (DurationPctRemainder != 0.f && !bStopped)
		{
			RemainingSecs += (DurationPctRemainder * Duration);
		}

		// Where the actor origin sits on the path, and how the path orients the actor (both before spin)
		const FVector PathLocation = ComputePathLocation(OutputPathState.BaseLocation, OutputPathState.BaseRotation, OutputPathState.CurrentPathPos);
		const FQuat PathOrientation = ComputeMoveOrientation(OutputPathState.CurrentPathPos, OutputPathState.BaseLocation, OutputPathState.BaseRotation);

		// Apply the spin: world spins go on top of the path orientation, local spins go underneath it
		FQuat WorldSpin, LocalSpin;
		ComputeSpinQuats(OutputPathState.SpinAngles, WorldSpin, LocalSpin);
		const FQuat DesiredOrientation = (WorldSpin * PathOrientation * LocalSpin).GetNormalized();

		// The pivot rides along the path rigidly with the unspun actor. Rotating around it means the origin
		// is placed so that the pivot point stays put. With no spin (or a zero pivot) this is just PathLocation.
		const FVector ScaledSpinPivotOffset = UpdatedComponent->GetComponentScale() * SpinPivotOffset;
		const FVector DesiredLocation = PathLocation + PathOrientation.RotateVector(ScaledSpinPivotOffset) - DesiredOrientation.RotateVector(ScaledSpinPivotOffset);

#if ENABLE_DRAW_DEBUG
		if (bDrawDebugPivot && IsInGameThread())
		{
			if (const UWorld* World = UpdatedComponent->GetWorld())
			{
				const FVector PivotWorld = PathLocation + PathOrientation.RotateVector(ScaledSpinPivotOffset);
				DrawDebugSphere(World, PivotWorld, 8.f, 12, FColor::Yellow, false, -1.f, SDPG_Foreground, 1.f);
				DrawDebugLine(World, DesiredLocation, PivotWorld, FColor::Yellow, false, -1.f, SDPG_Foreground, 0.5f);
			}
		}
#endif

		// Move the object
		FHitResult IgnoredHit(1.f);
		UpdatedComponent->MoveComponent(DesiredLocation - UpdatedComponent->GetComponentLocation(), DesiredOrientation, false, &IgnoredHit);
	}

	// Capture final state
	FVector Velocity = (UpdatedComponent->GetComponentLocation() - StartingLocation) / DeltaSeconds;

	// Compute angular velocity
	FRotator NewRotation = UpdatedComponent->GetComponentRotation();
	FVector AngularVelocityDegrees = UMovementUtils::ComputeAngularVelocityDegrees(StartingRotation, NewRotation, DeltaSeconds);
	
	OutputMoveState.SetTransforms_WorldSpace( UpdatedComponent->GetComponentLocation(),
		                                      NewRotation,
											  Velocity,
											  AngularVelocityDegrees,
											  nullptr ); // no movement base

	UpdatedComponent->ComponentVelocity = Velocity;
}

void UFollowPathMode::Activate(const FMoverEventContext& Context, FName PrevModeName, const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, FMoverSyncState* OutSyncState, FMoverAuxStateContext* OutAuxState)
{
	Super::Activate(Context, PrevModeName, SimContext, StartState, OutSyncState, OutAuxState);
	
	UpdateControlPoints(true);
	TimeMultiplier = 1.f / (Duration > UE_KINDA_SMALL_NUMBER ? Duration : UE_KINDA_SMALL_NUMBER);
}

void UFollowPathMode::UpdateControlPoints(bool InForceUpdate)
{
	// The same component the simulation resolves relative control points against, so cached tangents match the simulated path.
	// Falls back to the actor root when there's no mover component, e.g. when editing the mode's defaults.
	const UMoverComponent* MoverComponent = GetMoverComponent();
	const USceneComponent* UpdatedComponent = MoverComponent ? MoverComponent->GetUpdatedComponent() : nullptr;
	const UObject* OwnerObject = GetOuter();

	while (UpdatedComponent == nullptr && OwnerObject != nullptr)
	{
		if (const AActor* OwnerActor = Cast<const AActor>(OwnerObject))
		{
			UpdatedComponent = OwnerActor->GetRootComponent();
			break;
		}
		else
		{
			OwnerObject = OwnerObject->GetOuter();
		}
	}

	if (UpdatedComponent != nullptr)
	{
		if (InForceUpdate == true)
		{
			const FVector BasePosition = UpdatedComponent->GetComponentLocation();
			const FQuat BaseRotation = UpdatedComponent->GetComponentQuat();

			TotalDistance = 0.0f;
			ControlPointPathTangents.SetNumUninitialized(ControlPoints.Num());

			if (ControlPoints.Num() > 0)
			{
				// World space positions of every control point. Relative points are rotated by the actor's orientation.
				TArray<FVector> ResolvedPositions;
				ResolvedPositions.Reserve(ControlPoints.Num());
				for (const FInterpControlPoint& Point : ControlPoints)
				{
					ResolvedPositions.Add(ResolveControlPointPosition(Point, BasePosition, BaseRotation));
				}

				FVector CurrentPos = ResolvedPositions[0];

				// Calculate the distances from point to point
				for (int32 ControlPoint = 0; ControlPoint < ControlPoints.Num(); ControlPoint++)
				{
					if (ControlPoint + 1 < ControlPoints.Num())
					{
						const FVector NextPosition = ResolvedPositions[ControlPoint + 1];
						ControlPoints[ControlPoint].DistanceToNext = (NextPosition - CurrentPos).Size();

						TotalDistance += ControlPoints[ControlPoint].DistanceToNext;
						CurrentPos = NextPosition;
					}
					else
					{
						ControlPoints[ControlPoint].DistanceToNext = 0.0f;
						ControlPoints[ControlPoint].Percentage = 1.0f;
						ControlPoints[ControlPoint].StartTime = 1.0f;
					}
				}
				float Percent = 0.0f;
				// Use the distance to determine what % of time to spend going from each point
				for (int32 ControlPoint = 0; ControlPoint < ControlPoints.Num(); ControlPoint++)
				{
					ControlPoints[ControlPoint].StartTime = Percent;
					if (ControlPoints[ControlPoint].DistanceToNext != 0.0f)
					{
						ControlPoints[ControlPoint].Percentage = ControlPoints[ControlPoint].DistanceToNext / TotalDistance;
						Percent += ControlPoints[ControlPoint].Percentage;
					}
				}

				// Calculate the path tangent for each point
				if (ControlPoints.Num() > 1)
				{
					for (int32 i = 0; i < ControlPoints.Num(); ++i)
					{
						if (i == 0)	// Special case: first point only has 1 influence
						{
							ControlPointPathTangents[i] = (ResolvedPositions[i+1] - ResolvedPositions[i]).GetSafeNormal();
						}
						else if (i == ControlPoints.Num() - 1)	// Special case: last point only has 1 influence
						{
							ControlPointPathTangents[i] = (ResolvedPositions[i] - ResolvedPositions[i-1]).GetSafeNormal();
						}
						else
						{
							ControlPointPathTangents[i] = ( (ResolvedPositions[i] - ResolvedPositions[i-1]).GetSafeNormal()
														  + (ResolvedPositions[i+1] - ResolvedPositions[i]).GetSafeNormal() );

							ControlPointPathTangents[i].Normalize();
						}
					}
				}
				else
				{
					ControlPointPathTangents[0] = FVector::ForwardVector;
				}
			}
		}
	}
}


float UFollowPathMode::CalculateNewPathPct(float InPathPct, float InDirectionMod, float InDeltaSecs, bool& OutStopped, float& OutTimeRemainder, float& OutNewDirectionMod) const
{
	OutTimeRemainder = 0.0f;
	float NewPathPct = InPathPct;
	OutStopped = false;
	OutNewDirectionMod = InDirectionMod;

	NewPathPct += ((InDeltaSecs * TimeMultiplier) * InDirectionMod);
	if (NewPathPct >= 1.0f)
	{
		OutTimeRemainder = NewPathPct - 1.0f;
		if (BehaviourType == EInterpToBehaviourType::OneShot)
		{
			NewPathPct = 1.0f;
			OutStopped = true;
		}
		else if (BehaviourType == EInterpToBehaviourType::Loop_Reset)
		{
			NewPathPct = 0.0f;
		}
		else  // PingPong: reverse direction
		{
			OutNewDirectionMod = -InDirectionMod;
			NewPathPct = 1.0f;
		}
	}
	else if (NewPathPct < 0.0f)
	{
		OutTimeRemainder = -NewPathPct;
		if (BehaviourType == EInterpToBehaviourType::OneShot_Reverse)
		{
			NewPathPct = 0.0f;
			OutStopped = true;
		}
		else if (BehaviourType == EInterpToBehaviourType::PingPong)
		{
			OutNewDirectionMod = -InDirectionMod;
			NewPathPct = 0.0f;
		}
	}

	return NewPathPct;
}



FVector UFollowPathMode::ResolveControlPointPosition(const FInterpControlPoint& Point, const FVector& BaseLocation, const FQuat& BaseRotation) const
{
	// Relative points are offsets in the local space of the actor when pathing began, so they must be rotated
	// by that orientation before being added to the base location. Absolute points are already in world space.
	return Point.bPositionIsRelative ? BaseLocation + BaseRotation.RotateVector(Point.PositionControlPoint) : Point.PositionControlPoint;
}

FVector UFollowPathMode::ComputePathLocation(const FVector& BaseLocation, const FQuat& BaseRotation, const float TargetPathPct) const
{
	// Fallback if no segment is found: the first control point, or the base location if there is none
	FVector NewPosition = (ControlPoints.Num() > 0) ? ResolveControlPointPosition(ControlPoints[0], BaseLocation, BaseRotation) : BaseLocation;

	//Find current control point
	float PathPct = 0.0f;
	int32 CurrentControlPoint = INDEX_NONE;
	// Always use the end point if we are at the end 
	if (TargetPathPct >= 1.0f)
	{
		CurrentControlPoint = ControlPoints.Num() - 1;
	}
	else
	{
		for (int32 iSpline = 0; iSpline < ControlPoints.Num(); iSpline++)
		{
			float NextTime = PathPct + ControlPoints[iSpline].Percentage;
			if (TargetPathPct < NextTime)
			{
				CurrentControlPoint = iSpline;
				break;
			}
			PathPct = NextTime;
		}
	}
	// If we found a valid control point get the position between it and the next
	if (CurrentControlPoint != INDEX_NONE)
	{
		float Base = TargetPathPct - ControlPoints[CurrentControlPoint].StartTime;
		float ThisAlpha = Base / ControlPoints[CurrentControlPoint].Percentage;
		FVector BeginControlPoint = ResolveControlPointPosition(ControlPoints[CurrentControlPoint], BaseLocation, BaseRotation);

		int32 NextControlPoint = FMath::Clamp(CurrentControlPoint + 1, 0, ControlPoints.Num() - 1);
		FVector EndControlPoint = ResolveControlPointPosition(ControlPoints[NextControlPoint], BaseLocation, BaseRotation);

		NewPosition = FMath::Lerp(BeginControlPoint, EndControlPoint, ThisAlpha);
	}

	return NewPosition;
}

FQuat UFollowPathMode::ComputeMoveOrientation(const float TargetPathPos, const FVector& BaseLocation, const FQuat& BaseRotation) const
{
	FQuat ReturnOrientation;

	if (RotationType == EFollowPathRotationType::AlignWithPathTangents)
	{
		ReturnOrientation = ComputeInterpolatedTangentFromPathPct(TargetPathPos).ToOrientationQuat();
	}
	else if (RotationType == EFollowPathRotationType::AlignWithPath)
	{
		ReturnOrientation = ComputeTangentFromPathPct(TargetPathPos, BaseLocation, BaseRotation).ToOrientationQuat();
	}
	else if (RotationType == EFollowPathRotationType::Fixed)
	{
		// Keep the orientation the actor had when pathing started. (The component's current rotation can't be
		// used here since it includes the spin.)
		ReturnOrientation = BaseRotation;
	}
	else
	{
		UE_LOGF(LogMover, Warning, "EFollowPathRotationType %i is not supported yet. Using default orietation instead", int(RotationType));
		ReturnOrientation = BaseRotation;
	}

	return ReturnOrientation;
}

void UFollowPathMode::ComputeSpinQuats(const FVector& SpinAnglesDegrees, FQuat& OutWorldSpin, FQuat& OutLocalSpin) const
{
	OutWorldSpin = FQuat::Identity;
	OutLocalSpin = FQuat::Identity;

	const FFollowPathSpinAxis* const Axes[3] = { &SpinX, &SpinY, &SpinZ };
	const FVector AxisDirections[3] = { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector };

	for (int32 i = 0; i < 3; ++i)
	{
		const FQuat AxisSpin(AxisDirections[i], FMath::DegreesToRadians(SpinAnglesDegrees[i]));

		if (Axes[i]->Space == EFollowPathSpinSpace::World)
		{
			OutWorldSpin = AxisSpin * OutWorldSpin;		// each later axis is applied after the previous ones, around the fixed world axes
		}
		else
		{
			OutLocalSpin = OutLocalSpin * AxisSpin;		// each later axis is applied around the already-rotated local axes
		}
	}
}

FVector UFollowPathMode::ComputeInterpolatedTangentFromPathPct(const float PathPct) const
{
	if (ControlPoints.IsEmpty())
	{
		return FVector::ForwardVector;
	}

	FVector InfluenceTangentA(FVector::ForwardVector), InfluenceTangentB(FVector::ForwardVector);
	float InfluencePctA(0.5f), InfluencePctB(0.5f);

	if (PathPct <= 0.f || ControlPoints.Num() == 1)
	{
		InfluenceTangentA = InfluenceTangentB = ControlPointPathTangents[0];
		InfluencePctA = InfluencePctB = ControlPoints[0].Percentage;

	}
	else if (PathPct >= 1.f)
	{
		InfluenceTangentA = InfluenceTangentB = ControlPointPathTangents[ControlPoints.Num() - 1];
		InfluencePctA = InfluencePctB = ControlPoints[ControlPoints.Num() - 1].Percentage;

	}
	else
	{
		for (int32 i = 0; i < ControlPoints.Num() - 1; ++i)
		{
			if (PathPct < ControlPoints[i+1].StartTime)
			{
				InfluenceTangentA = ControlPointPathTangents[i];
				InfluencePctA = ControlPoints[i].StartTime;

				InfluenceTangentB = ControlPointPathTangents[i+1];
				InfluencePctB = ControlPoints[i+1].StartTime;
				break;
			}
		}
	}


	// Get the weighted average between influences
	float TotalWeight = InfluencePctB - InfluencePctA;

	if (FMath::IsNearlyZero(TotalWeight))
	{
		return (InfluenceTangentA + InfluenceTangentB).GetSafeNormal();
	}

	FVector InterpolatedTangent = (InfluenceTangentA * (1.f - (FMath::Abs(InfluencePctA - PathPct) / TotalWeight)))
								+ (InfluenceTangentB * (1.f - (FMath::Abs(InfluencePctB - PathPct) / TotalWeight)));

	return InterpolatedTangent.GetSafeNormal();
}

FVector UFollowPathMode::ComputeTangentFromPathPct(const float PathPct, const FVector& BaseLocation, const FQuat& BaseRotation) const
{
	if (ControlPoints.Num() > 1)
	{
		float PathPctAtNextPoint = 0.f;

		for (int32 i=0; i < ControlPoints.Num()-1; ++i)
		{
			PathPctAtNextPoint += ControlPoints[i].Percentage;
			if (PathPct < PathPctAtNextPoint)
			{
				const FVector FromPos = ResolveControlPointPosition(ControlPoints[i], BaseLocation, BaseRotation);
				const FVector ToPos   = ResolveControlPointPosition(ControlPoints[i+1], BaseLocation, BaseRotation);

				return (ToPos-FromPos).GetSafeNormal();
			}
		}
	}
	return FVector::ForwardVector;
}


#if WITH_EDITOR
void UFollowPathMode::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (ControlPoints.Num() != 0)
	{
		UpdateControlPoints(true);
	}
}


#endif // WITH_EDITOR




FMoverDataStructBase* FFollowPathState::Clone() const
{
	FFollowPathState* CopyPtr = new FFollowPathState(*this);
	return CopyPtr;
}
