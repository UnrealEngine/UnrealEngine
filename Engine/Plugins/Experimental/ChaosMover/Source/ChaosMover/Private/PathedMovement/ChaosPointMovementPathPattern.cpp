// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/PathedMovement/ChaosPointMovementPathPattern.h"

#include "DebugRenderSceneProxy.h"
#include "Kismet/KismetMathLibrary.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "Framework/Threading.h"
#include "ChaosMover/PathedMovement/ChaosPathedMovementMode.h"
#include "ChaosMover/PathedMovement/ChaosPathedMovementDebugDrawComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosPointMovementPathPattern)

void UChaosPointMovementPathPattern::InitializePattern(UChaosMoverSimulation* InSimulation)
{
	Super::InitializePattern(InSimulation);

	RefreshAssignedPointProgress(true);
}

#if WITH_EDITOR
void UChaosPointMovementPathPattern::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	RefreshAssignedPointProgress(true);
}
#endif

void UChaosPointMovementPathPattern::AppendDebugDrawElements(UChaosPathedMovementDebugDrawComponent& DebugDrawComp, FBoxSphereBounds::Builder& InOutDebugBoundsBuilder)
{
	if (!PathPoints.IsEmpty())
	{
		const FTransform& PathOriginTransform = Simulation ? Simulation->GetMovementBasisTransform() : FTransform::Identity;
		FVector PrevPointLocation = PathOriginTransform.GetLocation();
		for (const FChaosPointMovementPathPoint& PathPoint : PathPoints)
		{
			DebugDrawComp.DebugSpheres.Emplace(4.f, PrevPointLocation, PatternDebugDrawColor);

			FVector PointLocation = PathPoint.WorldLoc;
			if (PathPoint.Basis == EChaosPointMovementLocationBasis::PreviousPoint)
			{
				PointLocation = PrevPointLocation + PathPoint.Location;	
			}
			else if (PathPoint.Basis == EChaosPointMovementLocationBasis::PathOrigin)
			{
				PointLocation = PathOriginTransform.TransformPositionNoScale(PathPoint.Location);
			}
			
			DebugDrawComp.DebugLines.Emplace(PrevPointLocation, PointLocation, PatternDebugDrawColor, 1.f);
			InOutDebugBoundsBuilder += PointLocation;
			
			PrevPointLocation = PointLocation;
		}

		DebugDrawComp.DebugSpheres.Emplace(4.f, PrevPointLocation, PatternDebugDrawColor);
	}
}

FTransform UChaosPointMovementPathPattern::CalcUnmaskedTargetRelativeTransform(float PatternProgress, const FTransform& CurTargetTransform) const
{
	// The destination point is the first point at or equal to the target progress
	int32 DestPointIdx = 0;
	for (; DestPointIdx < PathPoints.Num() && PathPoints[DestPointIdx].Progress < PatternProgress; ++DestPointIdx) {}

	if (PathPoints.IsValidIndex(DestPointIdx))
	{
		const FTransform& PathBasis = Simulation ? Simulation->GetMovementBasisTransform() : FTransform::Identity;
		const FChaosPointMovementPathPoint& NextPoint = PathPoints[DestPointIdx];
		FChaosPointMovementPathPoint PrevPoint;
		if (DestPointIdx > 0)
		{
			PrevPoint = PathPoints[DestPointIdx - 1];
		}
		else
		{
			PrevPoint.WorldLoc = PathBasis.GetLocation();
		}

		const float ProgressSinceLastPoint = PatternProgress - PrevPoint.Progress;
		const float Alpha = (PatternProgress == PrevPoint.Progress) ? 0.0f : ProgressSinceLastPoint / (NextPoint.Progress - PrevPoint.Progress);
		
		// Point locations are calculated in world space, but path targets need to be provided as relative transforms
		const FVector TargetWorldLoc = UKismetMathLibrary::VLerp(PrevPoint.WorldLoc, NextPoint.WorldLoc, Alpha);
		const FVector TargetRelativeLoc = PathBasis.InverseTransformPositionNoScale(TargetWorldLoc);

		return FTransform(TargetRelativeLoc);
	}
	return FTransform::Identity;
}

void UChaosPointMovementPathPattern::RefreshAssignedPointProgress(bool bForceRefresh) const
{
	Chaos::EnsureIsInGameThreadContext();

	if (!bHasAssignedPointProgress || bForceRefresh)
	{
		TotalPathDistance = 0.f;
		
		const FTransform& PathBasis = Simulation ? Simulation->GetMovementBasisTransform() : FTransform::Identity;
		FVector PrevPointLocation = PathBasis.GetLocation();

		// Run through and establish point locations and distance
		for (const FChaosPointMovementPathPoint& PathPoint : PathPoints)
		{
			if (PathPoint.Basis == EChaosPointMovementLocationBasis::PreviousPoint)
			{
				PathPoint.WorldLoc = PrevPointLocation + PathPoint.Location;	
			}
			else if (PathPoint.Basis == EChaosPointMovementLocationBasis::PathOrigin)
			{
				PathPoint.WorldLoc = PathBasis.TransformPositionNoScale(PathPoint.Location);
			}
			
			const float DistanceFromPrevious = (PathPoint.WorldLoc - PrevPointLocation).Size();
			TotalPathDistance += DistanceFromPrevious;
			PathPoint.DistanceFromStart = TotalPathDistance;

			PrevPointLocation = PathPoint.WorldLoc;
		}

		// Go through again and assign progress based on distance
		for (const FChaosPointMovementPathPoint& PathPoint : PathPoints)
		{
			PathPoint.Progress = UKismetMathLibrary::SafeDivide(PathPoint.DistanceFromStart, TotalPathDistance);
		}
		
		bHasAssignedPointProgress = true;
	}
}
