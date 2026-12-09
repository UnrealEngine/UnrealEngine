// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNavMeshNavigationFragments.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Algo/AnyOf.h"
#include "Algo/BinarySearch.h"
#include "MassNavMeshNavigationUtils.h"
#include "NavCorridor.h"

// Make a new short corridor

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNavMeshNavigationFragments)
bool FMassNavMeshShortPathFragment::RequestShortPath(const TSharedPtr<FNavCorridor>& NavCorridor, const int32 InNavCorridorStartIndex, const uint8 InNumLeadingPoints,
	const float InEndReachedDistance, const int32 InUpdatePortalIndex, const float InUpdatePointReachRadius, const float InUpdatePointReachHeight,
	TConstArrayView<FMassNavMeshPathSection> InSections)
{
	Reset();
	RequestSerial++;
	EndReachedDistance = InEndReachedDistance;

	TArray<FNavCorridorPortal>& NavCorridorPortals = NavCorridor->Portals;
	int32 PortalNum = NavCorridorPortals.Num();

	// When the requested update portal is within reach, stop the short path NumPointsBeyondUpdate points past it so that it becomes the update point.
	// A portal further in is normally left to the next short path, but when the rest of the path fits in this one there is no next short path.
	const int32 UpdatePortalOffset = InUpdatePortalIndex - InNavCorridorStartIndex;
	const bool bRestOfPathFits = PortalNum - InNavCorridorStartIndex <= MaxPoints;
	const bool bUpdateAtPortal = InUpdatePortalIndex != INDEX_NONE && UpdatePortalOffset > 0
		&& (UpdatePortalOffset <= MaxPoints - NumPointsBeyondUpdate || bRestOfPathFits);
	const int32 MaxNumPoints = bUpdateAtPortal ? FMath::Min<int32>(MaxPoints, UpdatePortalOffset + 1 + NumPointsBeyondUpdate) : MaxPoints;

	// Sections follow each other along the path, so their start and end portals only go up. The only ones that tell anything of a point are
	// the one it is in and the one ending there, so each point only looks from the first section that hasn't ended before it, up to the
	// first one starting after it.
	int32 FirstSectionIndex = Algo::LowerBoundBy(InSections, InNavCorridorStartIndex,
		[](const FMassNavMeshPathSection& Section) { return Section.EndPortalIndex; });

	// Copy Portals from the StartIndex
	for(; NumPoints < MaxNumPoints && (InNavCorridorStartIndex + NumPoints) < PortalNum; NumPoints++)
	{
		const FNavCorridorPortal& SourcePortal = NavCorridorPortals[InNavCorridorStartIndex + NumPoints];
		
		FMassNavMeshPathPoint& Point = Points[NumPoints];
		Point.Left = SourcePortal.Left;
		Point.Right = SourcePortal.Right;
		Point.Position = SourcePortal.Location;

		const int32 PortalIndex = InNavCorridorStartIndex + NumPoints;
		Point.bNoBoundaryToNext = false;
		Point.bNavLinkToNext = false;
		while (FirstSectionIndex < InSections.Num() && InSections[FirstSectionIndex].EndPortalIndex < PortalIndex)
		{
			FirstSectionIndex++;
		}
		for (int32 SectionIndex = FirstSectionIndex;
			SectionIndex < InSections.Num() && InSections[SectionIndex].StartPortalIndex <= PortalIndex; SectionIndex++)
		{
			const FMassNavMeshPathSection& Section = InSections[SectionIndex];
			const bool bAlongNavLink = Section.bIsNavLink && PortalIndex >= Section.StartPortalIndex && PortalIndex < Section.EndPortalIndex;
			const bool bBeforeKeptBoundaryPortal = PortalIndex == Section.EndPortalIndex && InSections.IsValidIndex(SectionIndex + 1)
				&& InSections[SectionIndex + 1].StartPortalIndex == PortalIndex + 1;
			Point.bNoBoundaryToNext |= bAlongNavLink || bBeforeKeptBoundaryPortal;
			Point.bNavLinkToNext |= bAlongNavLink;
			if (Section.bIsNavLink && Section.EndPortalIndex == PortalIndex && Section.StartPortalIndex >= InNavCorridorStartIndex)
			{
				LastNavLinkEndPointIndex = (uint8)NumPoints;
			}
		}
	}

	checkf(NumPoints >= 2, TEXT("Path should have at least 2 points at this stage, has %d."), NumPoints);

	// If we are not done with the main path, mark as partial.
	const int32 LastNavPathIndex = PortalNum-1;
	if (bUpdateAtPortal && UpdatePortalOffset < NumPoints - 1)
	{
		bPartialResult = true;
		UpdatePointIndex = (uint8)UpdatePortalOffset;
		bAgentMustReachUpdatePoint = true;
		UpdatePointReachRadius = InUpdatePointReachRadius;
		UpdatePointReachHeight = InUpdatePointReachHeight;
	}
	else if (InNavCorridorStartIndex + (NumPoints-1) < LastNavPathIndex)
	{
		bPartialResult = true;
		ensure(NumPoints == MaxPoints);
		UpdatePointIndex = (uint8)(NumPoints - NumPointsBeyondUpdate);
	}
	else
	{
		UpdatePointIndex = (uint8)(NumPoints - 1);

		// An update portal that is the last point, e.g. the end of a nav link the path ends with, must be reached by the agent itself
		// like anywhere else, rather than only arrived near like the end of a path, so that the link isn't finished while the agent is on it.
		if (bUpdateAtPortal && UpdatePortalOffset == NumPoints - 1)
		{
			bAgentMustReachUpdatePoint = true;
			UpdatePointReachRadius = InUpdatePointReachRadius;
			UpdatePointReachHeight = InUpdatePointReachHeight;
		}

		// Only looked for on the short path that ends the path, once per path, rather than on each short path along it.
		bPathHasNavLink = Algo::AnyOf(InSections, [](const FMassNavMeshPathSection& Section) { return Section.bIsNavLink; });
		bEndNearEarlierPath = bPathHasNavLink && UE::MassNavigation::IsPathEndNearEarlierPart(NavCorridorPortals, InEndReachedDistance);
	}

	// Calculate movement distance and tangent at each point.
	float PathDistance = 0.f;
	Points[0].Distance.Set(PathDistance);
	Points[0].Tangent = FMassSnorm8Vector2D((Points[1].Position - Points[0].Position).GetSafeNormal());
	
	for (uint8 PointIndex = 1; PointIndex < NumPoints; PointIndex++)
	{
		FMassNavMeshPathPoint& PrevPoint = Points[PointIndex - 1];
		FMassNavMeshPathPoint& Point = Points[PointIndex];
		const FVector& PrevPosition = PrevPoint.Position;
		const FVector& Position = Point.Position;
		const float DeltaDistance = FloatCastChecked<float>(FVector::Dist(PrevPosition, Position), UE::LWC::DefaultFloatPrecision);
		PathDistance += DeltaDistance;
		Point.Distance.Set(PathDistance);

		// Set tangent of Point
		if (PointIndex + 1 < NumPoints)
		{
			FMassNavMeshPathPoint& NextPoint = Points[PointIndex + 1];
			Point.Tangent = FMassSnorm8Vector2D(0.5 * ((Point.Position - PrevPoint.Position).GetSafeNormal() + (NextPoint.Position - Point.Position).GetSafeNormal()));
		}
		else
		{
			// Last point
			Point.Tangent = FMassSnorm8Vector2D((Point.Position - PrevPoint.Position).GetSafeNormal());
		}
	}

	// Update ProgressDistance to account for leading points. 
	MoveTargetProgressDistance = Points[InNumLeadingPoints].Distance.Get();
	
	bInitialized = true;
	
	return true;
}
