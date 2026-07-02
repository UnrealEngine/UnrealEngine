// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Rotator.h"
#include "Math/Vector.h"

/**
 * Read-only snapshot of the per-viewport navigation deltas EITF interactions accumulate on the
 * FViewportClientNavigationHelper.
 */
struct FEditorViewportNavigationState
{
	FVector LocationDelta = FVector::ZeroVector;
	FRotator OrbitDelta = FRotator::ZeroRotator;
	FRotator RotationDelta = FRotator::ZeroRotator;
	bool bIsMouseLooking = false;
};
