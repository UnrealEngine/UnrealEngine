// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Axis.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectMacros.h"

#include "DataflowStrokeCurves.generated.h"

#define UE_API DATAFLOWSTROKEFIELD_API

/**
* Which kind of viewport an angle was drawn in.
*
* Mirrors the editor's ELevelViewportType, which lives in an editor module the stored data cannot
* reach. Named after what the artist sees on the viewport rather than the axis pairs the editor
* enumerates them by, since that is what the angle list has to read back to them.
*/
UENUM()
enum class EDataflowStrokeViewType : uint8
{
	Perspective,
	Top,
	Bottom,
	Front,
	Back,
	Left,
	Right,

	/** An orthographic view that has been orbited off its axis. */
	OrthoFreelook,
};

/** One point along a curve, resolved onto the surface it was drawn against. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCurvePoint is experimental.") FDataflowStrokeCurvePoint
{
	GENERATED_BODY()

	/**
	* World position on the surface.
	* The shell offset is applied where the curve is drawn and displayed, so the stored point stays on
	* the surface and the offset can be retuned without redrawing.
	*/
	UPROPERTY(EditAnywhere, Category = "Point")
	FVector3f Position = FVector3f::ZeroVector;

	/**
	* Surface normal where the point was authored.
	* What keeps a re-snap from crossing to the far side of a thin shape, where the nearest triangle to
	* a point on one side of a limb is often the one on the other.
	*/
	UPROPERTY(EditAnywhere, Category = "Point")
	FVector3f Normal = FVector3f::UpVector;

	/** Pen pressure, or 1 when the curve was authored without it. */
	UPROPERTY(EditAnywhere, Category = "Point")
	float Weight = 1.0f;

	/**
	* False for a point carried past a gap rather than cast onto the surface.
	*
	* A stroke that leaves the silhouette, or crosses from the top of a head to the shoulders behind
	* it, has nothing usable under it. Those points are kept at the depth of the last good one instead
	* of being dropped, which holds the shape the artist drew. They are left alone by reprojection,
	* since there is no surface under them to follow.
	*/
	UPROPERTY(EditAnywhere, Category = "Point")
	bool bOnSurface = true;
};

/** How a stroke is cast onto the surface when it is committed. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCastSettings is experimental.") FDataflowStrokeCastSettings
{
	GENERATED_BODY()

	/**
	* How far a point may stand off the line through its neighbours before it is dropped, in centimetres.
	* Thins the point count a freehand stroke arrives with. Zero keeps every point.
	*/
	UPROPERTY(EditAnywhere, Category = "Stroke Casting", meta = (ClampMin = "0.0", UIMax = "2.0", Units = "cm"))
	float SimplifyTolerance = 0.1f;

	/**
	* How much further from the camera a point may land than the one before it, in centimetres.
	*
	* A stroke across the top of a head drifts past the silhouette and lands on the shoulders well
	* behind it, which reads as a jump in depth rather than anything the artist drew. Past this the
	* cast is refused and the point is held at the previous one's depth, so the stroke keeps going
	* where it was aimed. Zero takes whatever the cast returns.
	*/
	UPROPERTY(EditAnywhere, Category = "Stroke Casting", meta = (ClampMin = "0.0", UIMax = "50.0", Units = "cm"))
	float MaxDepthStep = 10.0f;

	/**
	* How far the surface under a point may turn away from the camera before the cast is refused, in degrees.
	*
	* Measured between the view ray and the surface normal at the hit. Near the silhouette the scalp is
	* seen edge on, so a stroke drawn out from the outline lands on it point after point and is laid flat
	* along the surface instead of leaving it. Past this angle the cast is refused and the point is held at
	* the previous landed point's depth, as for a point past the silhouette, so the stroke keeps the line
	* it was drawn with. The first point of a stroke always lands, so the root stays on the surface.
	*
	* 90 casts every point. Lower values keep more of a stroke off the surface;
	* 0 lands only the root and holds the rest of the stroke in the plane it was drawn in.
	*/
	UPROPERTY(EditAnywhere, Category = "Stroke Casting", meta = (ClampMin = "0.0", ClampMax = "90.0", UIMin = "0.0", UIMax = "90.0", Units = "deg"))
	float MaxSurfaceAngle = 90.0f;
};

/** One curve, that is a run of points drawn without lifting the pen. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCurve is experimental.") FDataflowStrokeCurve
{
	GENERATED_BODY()

	/** Width assumed for a curve authored without one, in centimetres. */
	static constexpr float DefaultWidth = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Curve")
	TArray<FDataflowStrokeCurvePoint> Points;

	/** A closed curve wraps, so its tangent and arc length stay continuous across the seam. */
	UPROPERTY(EditAnywhere, Category = "Curve")
	bool bClosed = false;

	/**
	* Brush width in centimetres, converted from the view height fraction it was drawn at.
	*
	* A width rather than a radius, because that is what Doodle's brush size is. Stored in world units
	* so a stroke means the same width on the model however far from the camera it was made, and
	* scaled per point by Weight, which is the pressure the brush size was multiplied by.
	*/
	UPROPERTY(EditAnywhere, Category = "Curve")
	float Width = DefaultWidth;

	UPROPERTY(EditAnywhere, Category = "Curve")
	FLinearColor Color = FLinearColor::White;

	/**
	* Camera this curve was last drawn from, or INDEX_NONE.
	* Provenance, so reopening that camera can offer the curve back for editing. Nothing about reading
	* the curve depends on it.
	*/
	UPROPERTY(EditAnywhere, Category = "Curve")
	int32 CameraIndex = INDEX_NONE;

	/** Settings the curve was cast with, so that reopening its angle casts it again the same way */
	UPROPERTY(EditAnywhere, Category = "Curve")
	FDataflowStrokeCastSettings CastSettings;

	/** A curve needs two points before it carries a direction. */
	bool IsValid() const
	{
		return Points.Num() >= 2;
	}
};

/** A camera a drawing was made from, kept so the viewport can be put back on it. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCamera is experimental.") FDataflowStrokeCamera
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Camera")
	FVector Origin = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Camera")
	FVector Direction = FVector::ForwardVector;

	/**
	* Point the viewport orbits around.
	*
	* Kept because restoring a camera otherwise leaves the pivot a fixed distance down the view
	* direction, which is rarely anywhere near the model and makes the next orbit swing wildly.
	*/
	UPROPERTY(EditAnywhere, Category = "Camera")
	FVector LookAt = FVector::ZeroVector;

	/** Horizontal field of view in degrees. Only read when the view is a perspective one. */
	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = "1.0", ClampMax = "179.0"))
	float FOVDegrees = 90.0f;

	/**
	* Perspective, or which orthographic view this was.
	*
	* Needed to put the viewport back, not to read the curves. Restoring an orthographic angle into a
	* perspective viewport would leave the canvas mapped through a projection the viewport no longer
	* has, and the strokes would come back off the surface they were drawn on.
	*/
	UPROPERTY(EditAnywhere, Category = "Camera")
	EDataflowStrokeViewType ViewType = EDataflowStrokeViewType::Perspective;

	/**
	* Zoom of an orthographic view. Ignored for a perspective one, which uses FOVDegrees instead.
	* Cannot be zero: the viewport divides by it.
	*/
	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = "0.001"))
	float OrthoZoom = 1000.0f;

	/** World to clip transform, used to put the curves back on screen when this camera is reopened. */
	UPROPERTY(EditAnywhere, Category = "Camera")
	FMatrix ViewProjection = FMatrix::Identity;

	/**
	* Axis of the plane this camera was mirrored across, or None if it was drawn from
	* Only used to label the angle, the source is found again by matching cameras rather than stored
	* so nothing has to be kept in sync when angles are deleted
	*/
	UPROPERTY(EditAnywhere, Category = "Camera")
	TEnumAsByte<EAxis::Type> MirrorAxis = EAxis::None;

	/** Position of the plane along MirrorAxis, in centimetres */
	UPROPERTY(EditAnywhere, Category = "Camera", meta = (Units = "cm"))
	float MirrorOffset = 0.0f;

	bool IsMirror() const
	{
		return MirrorAxis != EAxis::None;
	}
};

/** How a drawing is resolved against the surface that reaches the node. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCurves Settings is experimental.") FDataflowStrokeCurvesSettings
{
	GENERATED_BODY()

	/**
	* How far a point may be from the surface before it is dropped, in centimetres.
	*
	* Points are re-snapped onto whichever surface reaches the node, so a curve follows an edit made
	* upstream of it. This is what stops it following a mesh that has moved out from under it instead.
	* Always a hard limit, so a curve cannot reach a surface further away than this.
	*/
	UPROPERTY(EditAnywhere, Category = "Reprojection", meta = (ClampMin = "0.01", UIMax = "100.0", Units = "cm"))
	float SearchRadius = 10.0f;

	/**
	* Least agreement between a point's authored normal and the surface it re-snaps onto, as a dot product.
	*
	* Nearest point alone cannot tell the two sides of a thin shape apart, so without this a curve drawn
	* on the front of a limb can reappear on the back after a retopology. Zero rejects anything past
	* ninety degrees, which is enough for the usual case; raise it where the two sides are close together.
	*/
	UPROPERTY(EditAnywhere, Category = "Reprojection", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
	float NormalThreshold = 0.0f;
};

/**
* The accumulating pin type: every curve drawn against one surface, and the cameras they came from.
*
* Curves are kept in world space on the surface rather than as view space points, which is what lets one
* be read from any angle, shown while the artist draws from another, and carried onto a surface whose
* topology has changed. Blending them into a direction happens downstream in the sampler, so a whole
* chain of drawings has one set of settings rather than one per drawing.
*/
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCurves is experimental.") FDataflowStrokeCurves
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Stroke Curves")
	TArray<FDataflowStrokeCurve> Curves;

	/** Addressed by FDataflowStrokeCurve::CameraIndex. */
	UPROPERTY(EditAnywhere, Category = "Stroke Curves")
	TArray<FDataflowStrokeCamera> Cameras;

	/** Drop curves too short to carry a direction, so consumers can take every remaining one as usable. */
	UE_API void Sanitize();

	/** Concatenate another drawing, rebasing its camera indices onto this one's camera array. */
	UE_API void Append(FDataflowStrokeCurves&& InOther);
};

#undef UE_API
