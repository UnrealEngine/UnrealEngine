// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNavMeshNavigationFragments.h"

#include "AI/Navigation/NavigationTypes.h"
#include "NavCorridor.h"

// Make a new short corridor
bool FMassNavMeshShortPathFragment::RequestShortPath(const TSharedPtr<FNavCorridor>& NavCorridor, const int32 InNavCorridorStartIndex, const uint8 InNumLeadingPoints,
	const float InEndReachedDistance)
{
	Reset();
	EndReachedDistance = InEndReachedDistance;

	TArray<FNavCorridorPortal>& NavCorridorPortals = NavCorridor->Portals;
	int32 PortalNum = NavCorridorPortals.Num();

	// Copy Portals from the StartIndex
	for(; NumPoints < MaxPoints && (InNavCorridorStartIndex + NumPoints) < PortalNum; NumPoints++)
	{
		const FNavCorridorPortal& SourcePortal = NavCorridorPortals[InNavCorridorStartIndex + NumPoints];
		
		FMassNavMeshPathPoint& Point = Points[NumPoints];
		Point.Left = SourcePortal.Left;
		Point.Right = SourcePortal.Right;
		Point.Position = SourcePortal.Location;
	}

	checkf(NumPoints >= 2, TEXT("Path should have at least 2 points at this stage, has %d."), NumPoints);

	// If we are not done with the main path, mark as partial.
	const int32 LastNavPathIndex = PortalNum-1;
	if (InNavCorridorStartIndex + (NumPoints-1) < LastNavPathIndex)
	{
		bPartialResult = true;
		ensure(NumPoints == MaxPoints);
	}

	// Calculate movement distance and tangent at each point.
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

	// Update ProgressDistance to account for leading points. 
	ProgressDistance = Points[InNumLeadingPoints].Distance.Get();
	
	return true;
}
