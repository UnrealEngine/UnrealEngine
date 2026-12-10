// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/NavCorridorTestingLibrary.h"

#include "Kismet/KismetSystemLibrary.h"
#include "NavCorridorTestingComponent.h"
#include "NavigationData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavCorridorTestingLibrary)

FNavCorridorTestingResult UNavCorridorTestingLibrary::GetCorridorTestingResult(const UNavCorridorTestingComponent* Component)
{
	FNavCorridorTestingResult Result;

	if (!IsValid(Component))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component is None or invalid; pass a NavCorridorTestingComponent, e.g. the debug_comp of a NavCorridorTestingActor"));
		return Result;
	}

	// gated as UNavCorridorTestingComponent::CreateDebugSceneProxy gates its drawing
	if (const FNavPathSharedPtr& Path = Component->GetPath())
	{
		const TArray<FNavPathPoint>& PathPoints = Path->GetPathPoints();
		Result.PathPoints.Reserve(PathPoints.Num());
		for (const FNavPathPoint& PathPoint : PathPoints)
		{
			Result.PathPoints.Add(PathPoint.Location);
		}
		Result.bPathIsPartial = Path->IsPartial();
	}

	const FNavCorridor& Corridor = Component->GetCorridor();
	if (Corridor.IsValid())
	{
		Result.Portals.Reserve(Corridor.Portals.Num());
		for (const FNavCorridorPortal& Portal : Corridor.Portals)
		{
			FNavCorridorTestingPortal& Mirror = Result.Portals.AddDefaulted_GetRef();
			Mirror.Left = Portal.Left;
			Mirror.Right = Portal.Right;
			Mirror.Location = Portal.Location;
			Mirror.bIsPathCorner = Portal.bIsPathCorner;
		}
	}

	const FNavCorridorLocation& NearestPathLocation = Component->GetNearestPathLocation();
	if (NearestPathLocation.IsValid())
	{
		Result.NearestPathLocation = NearestPathLocation.Location;

		const FNavCorridorLocation& LookAheadPathLocation = Component->GetLookAheadPathLocation();
		if (LookAheadPathLocation.IsValid())
		{
			Result.LookAheadLocation = LookAheadPathLocation.Location;
			Result.ClampedLookAheadLocation = Component->GetClampedLookAheadLocation();
		}
	}

	return Result;
}
