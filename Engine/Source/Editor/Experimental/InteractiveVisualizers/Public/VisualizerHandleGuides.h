// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/TVariant.h"

class FPrimitiveDrawInterface;

namespace UE::InteractiveVisualizers
{

/** No trajectory to show, which is the case for every handle that acts on a click. */
struct FVisualizerHandleGuideNone
{
};

/** Trajectory along a line */
struct FVisualizerHandleGuideLine
{
	FVector StartLocal = FVector::ZeroVector;
	FVector EndLocal = FVector::ZeroVector;
};

/** Angles are degrees, measured from AxisULocal towards AxisVLocal. */
struct FVisualizerHandleGuideArc
{
	FVector CenterLocal = FVector::ZeroVector;

	FVector AxisULocal = FVector::XAxisVector;
	FVector AxisVLocal = FVector::YAxisVector;

	double Radius = 0.0;
	double MinAngleDegrees = 0.0;
	double MaxAngleDegrees = 0.0;
};

/** A handle draws one shape or none. */
using FVisualizerHandleGuide = TVariant<FVisualizerHandleGuideNone, FVisualizerHandleGuideLine, FVisualizerHandleGuideArc>;

/** Runs from StartLocal through the handle and past it by a fraction of that distance, so there is always visible travel to aim at. */
INTERACTIVEVISUALIZERS_API FVisualizerHandleGuide MakeVisualizerHandleGuideLine(const FVector& StartLocal, const FVector& HandleLocal);
INTERACTIVEVISUALIZERS_API FVisualizerHandleGuide MakeVisualizerHandleGuideArc(
	const FVector& CenterLocal,
	const FVector& AxisULocal,
	const FVector& AxisVLocal,
	double Radius,
	double MinAngleDegrees,
	double MaxAngleDegrees);

INTERACTIVEVISUALIZERS_API void DrawVisualizerHandleGuide(FPrimitiveDrawInterface& PDI, const FTransform& LocalToWorld, const FVisualizerHandleGuide& Guide);

/**
 * Draws a pie slice from Apex, spanning HalfAngleDegrees either side of Direction, in the plane perpendicular to PlaneNormal.
 * World space; Direction is projected into that plane, and neither vector needs to be normalized.
 *
 * Use the same Radius as the angle handles so they sit on the slice's corners. The visualizer draws it
 * directly rather than through a handle preset so it stays visible regardless of handle state.
 */
INTERACTIVEVISUALIZERS_API void DrawVisualizerAngleSector(
	FPrimitiveDrawInterface& PDI,
	const FVector& Apex,
	const FVector& Direction,
	const FVector& PlaneNormal,
	double Radius,
	double HalfAngleDegrees,
	int32 Sections,
	const FColor& Color,
	uint8 DepthPriority);

} // namespace UE::InteractiveVisualizers
