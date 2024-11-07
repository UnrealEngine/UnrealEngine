// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNavMeshNavigationFragments.h"

#include "AI/Navigation/NavigationTypes.h"

// Make a new short path
bool FMassNavMeshShortPathFragment::RequestShortPath(const TArray<FNavPathPoint>& NavPathPoints, const int32 NavPathStartIndex)
{
	Reset();

	// Copy PathPoints from the StartIndex
	for(; NumPoints < MaxPoints && (NavPathStartIndex + NumPoints) < NavPathPoints.Num(); NumPoints++)
	{
		FMassNavMeshPathPoint& Point = Points[NumPoints];
		Point.Position = NavPathPoints[NavPathStartIndex + NumPoints];
	}

	checkf(NumPoints >= 2, TEXT("Path should have at least 2 points at this stage, has %d."), NumPoints);

	// We are not done with the main path, mark as partial.
	const int32 LastNavPathIndex = NavPathPoints.Num()-1;
	if (NavPathStartIndex + (NumPoints-1) < LastNavPathIndex)
	{
		bPartialResult = true;
	}

	// Calculate movement distance at each point.
	float PathDistance = 0.f;
	Points[0].Distance.Set(PathDistance);
	for (uint8 PointIndex = 1; PointIndex < NumPoints; PointIndex++)
	{
		FMassNavMeshPathPoint& PrevPoint = Points[PointIndex - 1];
		FMassNavMeshPathPoint& Point = Points[PointIndex];
		const FVector& PrevPosition = PrevPoint.Position;
		const FVector& Position = Point.Position;
		const float DeltaDistance = FloatCastChecked<float>(FVector::Dist(PrevPosition, Position), UE::LWC::DefaultFloatPrecision);
		PathDistance += DeltaDistance;
		Point.Distance.Set(PathDistance);

		// Set tangent of PrevPoint
		const FVector& Tangent = (Point.Position - PrevPoint.Position).GetSafeNormal();
		PrevPoint.Tangent = FMassSnorm8Vector2D(Tangent);
	}
	
	return true;
}
