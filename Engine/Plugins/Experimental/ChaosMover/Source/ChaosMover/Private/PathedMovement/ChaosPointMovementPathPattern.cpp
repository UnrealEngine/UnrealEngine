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
		const FQuat TargetWorldRot = UKismetMathLibrary::Quat_Slerp(PrevPoint.WorldRot, NextPoint.WorldRot, Alpha);
		const FVector TargetRelativeLoc = PathBasis.InverseTransformPositionNoScale(TargetWorldLoc);
		const FQuat TargetRelativeRot = PathBasis.InverseTransformRotation(FQuat(TargetWorldRot));

		return FTransform(TargetRelativeRot, TargetRelativeLoc);
	}
	return FTransform::Identity;
}

void UChaosPointMovementPathPattern::RefreshAssignedPointProgress(bool bForceRefresh) const
{
	Chaos::EnsureIsInGameThreadContext();

	if (PathPoints.Num() > 0 && (!bHasAssignedPointProgress || bForceRefresh))
	{
		TotalPathDistance = 0.f;		
		const FTransform& PathBasis = Simulation ? Simulation->GetMovementBasisTransform() : FTransform::Identity;
		FVector PrevPointLocation = PathBasis.GetLocation();
		FQuat PrevPointRotation = PathBasis.GetRotation();
		int NumCollapsedIntervals = 0;

		// Run through and establish point locations and distance
		for (int PointIndex = 0; PointIndex < PathPoints.Num(); ++PointIndex)
		{
			const FChaosPointMovementPathPoint& PathPoint = PathPoints[PointIndex];
			switch (PathPoint.Basis)
			{
			case EChaosPointMovementLocationBasis::PreviousPoint:
				PathPoint.WorldLoc = PrevPointLocation + PathPoint.Location;
				break;
			case EChaosPointMovementLocationBasis::PathOrigin:
				PathPoint.WorldLoc = PathBasis.TransformPositionNoScale(PathPoint.Location);
				break;
			default:
				PathPoint.WorldLoc = PathPoint.Location;
				break;
			}

			switch (PathPoint.RotationBasis)
			{
			case EChaosPointMovementLocationBasis::PreviousPoint:
				PathPoint.WorldRot = PrevPointRotation * FQuat(PathPoint.Rotation);
				break;
			case EChaosPointMovementLocationBasis::PathOrigin:
				PathPoint.WorldRot = PathBasis.TransformRotation(FQuat(PathPoint.Rotation));
				break;
			default:
				PathPoint.WorldRot = FQuat(PathPoint.Rotation);
				break;
			}

			if (PointIndex > 0)
			{
				const float DistanceFromPrevious = (PathPoint.WorldLoc - PrevPointLocation).Size();
				if (DistanceFromPrevious < SMALL_NUMBER)
				{
					NumCollapsedIntervals++;
				}
				TotalPathDistance += DistanceFromPrevious;
			}
			PathPoint.PathDistanceFromStart = TotalPathDistance;

			PrevPointLocation = PathPoint.WorldLoc;
			PrevPointRotation = FQuat(PathPoint.WorldRot);
		}

		// Go through again and assign progress based on distance or number of points traveled if collapsed
		// Since C intervals of the N total intervals are collapsed, we assign C/N amount of total progress on collapsed intervals and 1-C/N on non collapsed intervals
		// Progress on each collapsed interval is 1/N ( = C/N / C)
		// Progress on non collapsed interval is the ratio of how long that interval is (d_i) and the total length along the path (D), normalized by the total progress on non collapsed intervals
		// If P(i) is the progress at the end of interval index i (i in [1,N]),
		// then the progress at the end of a collapsed interval is:
		//     P(i) = P(i-1) + 1/N
		// and the progress at the end of a non collapsed interval is:
		//     P(i) = P(i-1) + d(i)/D * (1-C/N)
		// The sum is given by:
		// Sum(P(i)) = C * 1/N + Sum(d(i)) / D * (1-C/N)
		// Since D = Sum(d(i)):
		// Sum(P(i)) = C * 1/N + D/D*(1-C/N) = C/N + 1*C/N = 1
		PathPoints[0].Progress = 0.0f;
		int NumIntervals = PathPoints.Num() - 1;
		if (NumIntervals > 0)
		{
			float PreviousProgress = 0.0f;
			float PreviousPathDistance = 0.0f;
			float TotalProgressOnCollapsedIntervals = FMath::Clamp(float(NumCollapsedIntervals) / float(NumIntervals), 0.0f, 1.0f);
			float TotalProgressOnSeparatedIntervals = FMath::Clamp(1.0f - TotalProgressOnCollapsedIntervals, 0.0f, 1.0f);
			float ProgressOnOneCollapsedInterval = (TotalProgressOnCollapsedIntervals > SMALL_NUMBER) ? (1.0f / float(NumIntervals)) : 0.0f;
			for (int PointIndex = 1; PointIndex < PathPoints.Num(); ++PointIndex)
			{
				const FChaosPointMovementPathPoint& PathPoint = PathPoints[PointIndex];
				float DistanceOnPathSincePrevious = PathPoint.PathDistanceFromStart - PreviousPathDistance;
				if (DistanceOnPathSincePrevious < SMALL_NUMBER)
				{
					// This is the end point of a collapsed interval, we increase progress by ProgressOnOneCollapsedInterval
					PathPoint.Progress = PreviousProgress + ProgressOnOneCollapsedInterval;
				}
				else
				{
					// This is the end point of a non collapsed interval, we increase progress by TotalProgressOnSeparatedIntervals * d(i)/D
					PathPoint.Progress = PreviousProgress + UKismetMathLibrary::SafeDivide(DistanceOnPathSincePrevious, TotalPathDistance) * TotalProgressOnSeparatedIntervals;
				}

				PathPoint.Progress = FMath::Clamp(PathPoint.Progress, 0.0f, 1.0f);
				PreviousProgress = PathPoint.Progress;
				PreviousPathDistance = PathPoint.PathDistanceFromStart;
			}
		}
		
		bHasAssignedPointProgress = true;
	}
}
