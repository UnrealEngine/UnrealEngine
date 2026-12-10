// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "UObject/ObjectMacros.h"

#include "DataflowStrokeViews.generated.h"

#define UE_API DATAFLOWSTROKEFIELD_API

/** How a stroke tangent becomes a world direction once it leaves the plane it was drawn in. */
UENUM()
enum class EDataflowStrokeLift : uint8
{
	/** Project onto the tangent plane of the nearest surface point. Requires a surface to sample against. */
	SurfaceTangent,

	/** Keep the direction in the view plane the stroke was drawn in. */
	ViewPlane,
};

/** One point along a stroke. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokePoint is experimental.") FDataflowStrokePoint
{
	GENERATED_BODY()

	/** Position in the view this point belongs to, normalized so (0,0) is the top left and (1,1) the bottom right. */
	UPROPERTY(EditAnywhere, Category = "Point")
	FVector2f Position = FVector2f::ZeroVector;

	/** Pen pressure, or 1 when the stroke was authored without it. */
	UPROPERTY(EditAnywhere, Category = "Point")
	float Weight = 1.0f;
};

/** One stroke, that is a run of points drawn without lifting the pen. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow Stroke is experimental.") FDataflowStroke
{
	GENERATED_BODY()

	/**
	* Brush size assumed for a stroke authored without one, as a fraction of the view height.
	* Doodle's medium brush is 15 units in a 1080 tall view box, which is this fraction of it.
	*/
	static constexpr float DefaultBrushSize = 15.0f / 1080.0f;

	UPROPERTY(EditAnywhere, Category = "Stroke")
	TArray<FDataflowStrokePoint> Points;

	/** A closed stroke wraps, so its tangent and arc length stay continuous across the seam. */
	UPROPERTY(EditAnywhere, Category = "Stroke")
	bool bClosed = false;

	/** Brush size as a fraction of the view height. */
	UPROPERTY(EditAnywhere, Category = "Stroke")
	float BrushSize = DefaultBrushSize;

	UPROPERTY(EditAnywhere, Category = "Stroke")
	FLinearColor Color = FLinearColor::White;

	/** A stroke needs two points before it carries a direction. */
	bool IsValid() const
	{
		return Points.Num() >= 2;
	}
};

/** How a drawing is read back once it has been made. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeView Settings is experimental.") FDataflowStrokeViewSettings
{
	GENERATED_BODY()

	/** Below this |dot(Normal, -ViewDirection)| the surface is too edge on for the drawing to be trusted. */
	UPROPERTY(EditAnywhere, Category = "Stroke View", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FacingThreshold = 0.1f;

	/** Where the drawn direction ends up once it is taken off the view plane. */
	UPROPERTY(EditAnywhere, Category = "Stroke View")
	EDataflowStrokeLift Lift = EDataflowStrokeLift::SurfaceTangent;
};

/**
* One drawing session from one camera.
* Points are stored as normalized view positions rather than world positions so the drawing survives any later edit to the surface, and so it does not depend on the resolution it was made at.
* Without the camera the points mean nothing, which is why it is frozen when the artist commits to an angle and the viewport is put back to it whenever the drawing is reopened.
* Together the points and the camera describe a set of rays, which is what the sampler measures distances against, in centimetres.
*/
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeView is experimental.") FDataflowStrokeView
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Strokes")
	TArray<FDataflowStroke> Strokes;

	/** World to clip transform of the camera frozen for this view. */
	UPROPERTY(EditAnywhere, Category = "View")
	FMatrix ViewProjection = FMatrix::Identity;

	/** World position of that camera. */
	UPROPERTY(EditAnywhere, Category = "View")
	FVector ViewOrigin = FVector::ZeroVector;

	/** Direction that camera looks along. */
	UPROPERTY(EditAnywhere, Category = "View")
	FVector ViewDirection = FVector::ForwardVector;

	/**
	* Horizontal field of view of that camera, in degrees.
	* Only needed to put the viewport back where the drawing was made. Sampling works off
	* ViewProjection, which already carries the field of view and the aspect ratio it was made at.
	*/
	UPROPERTY(EditAnywhere, Category = "View", meta = (ClampMin = "1.0", ClampMax = "179.0"))
	float ViewFOVDegrees = 90.0f;

	/** Owned by the node rather than the drawing, and folded in as the view is read back out of it. */
	UPROPERTY(EditAnywhere, Category = "View")
	FDataflowStrokeViewSettings Settings;

	/** Drop strokes too short to carry a direction, so consumers can take every remaining one as usable. */
	void Sanitize();
};

/**
* The accumulating pin type: every drawing made against one surface.
*
* Each StrokeView node appends the one view it owns, so a chain of them carries every angle the artist drew from.
* Blending the views into a direction happens downstream in the sampler, where the surface normal is known: 
* blending earlier would throw away the weights that decide which view wins. 
* Keeping the views as data rather than a field also lets consumers other than the sampler read the drawing itself.
*/
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeViews is experimental.") FDataflowStrokeViews
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Stroke Views")
	TArray<FDataflowStrokeView> Views;
};

namespace UE::Dataflow::StrokeField
{
	/**
	* The two halves of a view's coordinate convention, shared so that sampling a drawing and showing
	* it back to the artist cannot drift apart.
	*
	* Deprojection is left to the engine because the clip space conventions are not ours to assume: a
	* reversed Z perspective projection and an orthographic one both come out of these correctly,
	* which is what lets everything downstream stay projection agnostic.
	*/

	/** Project a world position into normalized view space. False where it is behind the camera. */
	UE_API bool ProjectToViewSpace(const FMatrix& InViewProjection, const FVector& InPosition, FVector2f& OutViewPoint);

	/**
	* The world ray a normalized view space point stands for: the line of positions that could have
	* been under it. Spreading from the camera under a perspective projection, parallel under an
	* orthographic one.
	*/
	UE_API void DeprojectFromViewSpace(const FMatrix& InInverseViewProjection, const FVector2f& InViewPoint,
		FVector& OutOrigin, FVector& OutDirection);

	/**
	* Carry a point from the space of one projection into another's, through the world ray it stands for.
	*
	* Exact wherever both projections share a camera, which is the case that matters: the viewport is
	* put back where a drawing was made but may have been reshaped, or had its field of view changed,
	* in between. False where the point does not land in front of the destination camera.
	*/
	UE_API bool ReprojectViewPoint(const FMatrix& InFromInverseViewProjection, const FMatrix& InToViewProjection,
		const FVector2f& InViewPoint, FVector2f& OutViewPoint);
}

#undef UE_API
