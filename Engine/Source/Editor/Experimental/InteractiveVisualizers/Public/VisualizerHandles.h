// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoxTypes.h"
#include "CoreMinimal.h"
#include "FrameTypes.h"
#include "InputState.h"
#include "VisualizerInterfaces.h"

class FPrimitiveDrawInterface;
class IToolsContextQueriesAPI;
class IToolsContextRenderAPI;

struct FInputDeviceRay;

namespace UE::InteractiveVisualizers
{

/** Where one draggable point handle sits, in the visualized object's local space. */
struct FVisualizerHandle
{
	FVector LocalPosition = FVector::ZeroVector;

	/** Signed so dragging along it increases the driven property. */
	FVector OutwardAxisLocal = FVector::XAxisVector;

	/**
	 * Set to pick anywhere along the segment from LocalPosition instead of at a point. Such a handle is
	 * usually a shape the visualizer has already drawn and gives its own hover feedback for, so the sphere
	 * glyph skips it. Other glyphs still draw.
	 */
	TOptional<FVector> LocalEndPosition;

	/** False frees the drag to the screen plane, for a handle that rides a surface rather than a line. */
	bool bConstrainDragToOutwardAxis = true;
};

enum class EVisualizerHandleState : uint8
{
	Normal,
	Hovered,
	Selected
};

/** Shared by every handle guide, so trajectories read the same across visualizers. */
inline constexpr FColor VisualizerHandleGuideColor(140, 140, 140);

/** Global manipulator toggle, behind Editor.ITFVisualizer.EnableManipulators. */
INTERACTIVEVISUALIZERS_API bool AreVisualizerManipulatorsEnabled();

/** The default palette: white, hover yellow, selected orange. */
INTERACTIVEVISUALIZERS_API FColor GetVisualizerHandleColor(EVisualizerHandleState State);

/** How one handle looks in one state. Radii are logical pixels, scaled by the display's DPI when used. */
struct FVisualizerHandleStyle
{
	FColor Color = FColor::White;

	double LogicalRadius = 6.0;

	/**
	 * Pick radius, deliberately independent of LogicalRadius: restyling a handle smaller should not make it
	 * harder to click. Picking reads this from the Normal state, so a hit target never changes under hover.
	 */
	double HitLogicalRadius = 7.5;

	bool bDrawSelectionRing = true;
};

/** The shared style for a state: the default palette at the shared size. */
INTERACTIVEVISUALIZERS_API FVisualizerHandleStyle GetVisualizerHandleStyle(EVisualizerHandleState State);

/**
 * Draws a handle in the given style, plus a ring around it while selected.
 * Foreground, so handles stay visible where they overlap the shape they belong to.
 */
INTERACTIVEVISUALIZERS_API void DrawVisualizerHandle(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FVector& HandleWorld,
	EVisualizerHandleState State,
	const FVisualizerHandleStyle& Style);

/**
 * World radius a glyph of LogicalRadius spans at a point, so a custom shape can be drawn at the same
 * screen-constant size. Zero when the view is unavailable, which leaves nothing to scale against.
 */
INTERACTIVEVISUALIZERS_API double GetVisualizerHandleWorldRadius(IToolsContextRenderAPI& RenderAPI, const FVector& HandleWorld, double LogicalRadius);

/** The shared selection ring, so a custom shape keeps the same selection feedback as every other handle. */
INTERACTIVEVISUALIZERS_API void DrawVisualizerHandleSelectionRing(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FVector& HandleWorld,
	const FColor& Color,
	double LogicalRadius);

/** Angles are radians, measured from AxisU towards AxisV. */
INTERACTIVEVISUALIZERS_API void DrawDashedArc(
	FPrimitiveDrawInterface& PDI,
	const FVector& Center,
	const FVector& AxisU,
	const FVector& AxisV,
	double Radius,
	double MinAngle,
	double MaxAngle,
	const FColor& Color,
	double DashLength,
	uint8 DepthPriority);

/**
 * Analytic ray-vs-primitive against a handle drawn at the shared screen-space size
 */
INTERACTIVEVISUALIZERS_API FInputRayHit HitTestVisualizerHandleSphere(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FVector& HandleWorld,
	double HitLogicalRadius);
INTERACTIVEVISUALIZERS_API FInputRayHit HitTestVisualizerHandleSegment(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FVector& StartWorld,
	const FVector& EndWorld,
	double HitLogicalRadius);


struct FVisualizerHandlePickTarget
{
	TOptional<FVisualizerHandle> Placement;

	double HitLogicalRadius = 0.0;
};

/** Returns index of the handle the ray picks, or INDEX_NONE. A point handle beats a segment one whichever is nearer. */
INTERACTIVEVISUALIZERS_API int32 FindVisualizerHandleUnderRay(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FTransform& HandleToWorld,
	TArrayView<const FVisualizerHandlePickTarget> Targets,
	FInputRayHit& OutHit);

} // namespace UE::InteractiveVisualizers
