// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlanarConstraintSnapPolicy.h"
#include "SnappingUtils.h"

//////////////////////////////////////////////////////////////////////////
// FPlanarConstraintSnapPolicy

namespace PlanarConstraintSnapPolicyLocals
{
	constexpr FLazyName SnapTypeName(TEXT("PlanarConstraint"));
}

FPlanarConstraintSnapPolicy::FPlanarConstraintSnapPolicy()
{
	// Default to snapping to Y=0 in the XZ plane
	SnapPlane = FPlane(0.0f, 1.0f, 0.0f, 0.0f);
	bIsEnabled = false;

	//@TODO: Load settings from config
}

void FPlanarConstraintSnapPolicy::SnapScale(FVector& Point, const FVector& GridBase)
{
	// Do nothing
}

void FPlanarConstraintSnapPolicy::SnapPointToGrid(FVector& Point, const FVector& GridBase)
{
	if (bIsEnabled)
	{
		// Snap to within the plane
		Point = Point - (SnapPlane.PlaneDot(Point) * SnapPlane);
	}
}

void FPlanarConstraintSnapPolicy::SnapRotatorToGrid(FRotator& Rotation)
{
	// Do nothing
}

void FPlanarConstraintSnapPolicy::ClearSnappingHelpers(bool bClearImmediately)
{
}

void FPlanarConstraintSnapPolicy::DrawSnappingHelpers(const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
}

bool FPlanarConstraintSnapPolicy::IsTranslationSnappingEnabled() const
{
	return IsEnabled();
}

bool FPlanarConstraintSnapPolicy::IsRotationSnappingEnabled() const
{
	return false; // rotation snapping not supported
}

bool FPlanarConstraintSnapPolicy::IsScaleSnappingEnabled() const
{
	return false; // scale snapping not supported
}

TArray<FName> FPlanarConstraintSnapPolicy::GetSnapTypeNames() const
{
	return { PlanarConstraintSnapPolicyLocals::SnapTypeName };
}

bool FPlanarConstraintSnapPolicy::IsSnapTypeEnabled(FName InSnapTypeName) const
{
	if (InSnapTypeName == PlanarConstraintSnapPolicyLocals::SnapTypeName)
	{
		return IsEnabled();
	}
	return false;
}

void FPlanarConstraintSnapPolicy::SetSnapTypeEnabled(FName InSnapTypeName, bool bEnabled)
{
	if (InSnapTypeName == PlanarConstraintSnapPolicyLocals::SnapTypeName && IsEnabled() != bEnabled)
	{
		ToggleEnabled();
	}
}

bool FPlanarConstraintSnapPolicy::IsAnySnapTypeEnabled() const
{
	return IsEnabled();
}

bool FPlanarConstraintSnapPolicy::IsEnabled() const
{
	return bIsEnabled;
}

void FPlanarConstraintSnapPolicy::ToggleEnabled()
{
	bIsEnabled = !bIsEnabled;
	//@TODO: Persist to config

	FSnappingUtils::OnSnapTypeToggled().Broadcast(PlanarConstraintSnapPolicyLocals::SnapTypeName, bIsEnabled);
}
