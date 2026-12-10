// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/StrokeField/DataflowStrokeCurves.h"
#include "UObject/ObjectPtr.h"

#include "DataflowStrokeCurveSamplerNode.generated.h"

class UDataflowMesh;

/**
* Turns a set of drawn curves into a field.
*
* Curves arrive already on the surface, so a sample takes its direction from whichever curves are
* nearest it in world space. Nothing has to guess which drawing owns a point the way a set of view
* space strokes does, and a curve on the far side of the model stays out of it by being far away.
*
* Param is the normalized arc length along the nearest curve, which is what lets a gradient curve with
* the garment instead of being cut by a plane the way a world space linear gradient is. Measured in
* world units, so it keeps its pace wherever the drawing was made.
*
* One sampler serves a whole chain of StrokeCurves nodes: the blend has a single set of settings rather
* than one per drawing.
*/
USTRUCT(meta = (Experimental, Icon = "Icons.EyeDropper"))
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCurveSamplerNode is experimental.") FDataflowStrokeCurveSamplerNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowStrokeCurveSamplerNode, "StrokeCurveSampler", "Samplers", "Doodle Draw Stroke Curve Direction Guide Groom Fiber Flow")

public:
	FDataflowStrokeCurveSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/** Every curve to blend, accumulated by a chain of StrokeCurves nodes. */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	FDataflowStrokeCurves Curves;

	/**
	* Surface the directions are laid against, and that tells the two sides of a thin shape apart.
	* Without it curves contribute by distance alone and directions keep the slope they were drawn with.
	* Passed through so selecting this node shows the field over the mesh it was drawn on.
	*/
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Surface"))
	TObjectPtr<UDataflowMesh> Surface;

	/** Direction of the drawn flow. */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowVectorSampler Vector;

	/** Pen pressure of the drawn flow. */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowFloatSampler Weight;

	/** Normalized arc length along the nearest curve. */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowFloatSampler Param;

	/**
	* World length, in centimetres, of the curve still ahead of the sample.
	*
	* Param says how far along a curve a sample is as a fraction; this says how much of it is left in
	* world units. What a groom wants for strand length, since it lets the artist draw how long the
	* hair is in the same stroke that says which way it goes.
	*
	* A stroke is one strand's path rather than a length handed to everything beneath it, so one drawn
	* from the crown to the neck grows long hair at the crown and short hair at the neck. Taking the
	* whole curve instead would give the hair at the neck the length of the journey that reached it.
	*
	* Falls to zero at an open curve's end. A closed curve has no end to run out at, so it reports its
	* whole length throughout.
	*/
	UPROPERTY(meta = (DataflowOutput))
	FDataflowFloatSampler Length;

	/**
	* How wide the blend between curves is, in centimetres.
	*
	* Not a limit on where the drawing reaches: where fewer than Neighbour Count curves lie within it,
	* the blend opens up until that many are found. Raising it mixes more of the drawing together,
	* lowering it lets each stroke hold its own ground, and neither can leave a hole.
	*
	* A plain world space distance, so it means the same wherever on the model the sample lands.
	* Measured across the surface once Normal Reach Scale is raised above one.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.1", UIMax = "100.0", Units = "cm"))
	float FalloffRadius = 10.0f;

	/**
	* How many curves a sample reaches for where the falloff radius alone would find too few.
	*
	* What makes the drawing answer everywhere, so space left between strokes reads as the strokes
	* either side of it rather than as the fallback direction, and the artist can draw what the shape
	* needs instead of filling the model to keep the defaults out.
	*
	* How many have a say, that is. One further out is always fetched as well and left at the edge
	* of the blend carrying nothing, which is what keeps the direction steady as curves enter and
	* leave. Raising this reaches further before the search gives up, which tells only where the
	* drawing is sparse.
	*
	* Two is the fewest that can mix. Where two curves tie for nearest, both have to sit inside the
	* edge or the pair of them weigh nothing and the sample falls back to naming one, which reads as
	* a seam down the line where the nearer of them changes.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "2", UIMin = "2", UIMax = "8"))
	int32 NeighbourCount = 3;

	/**
	* How much further the field reaches straight out from the surface than it does across it.
	*
	* One is the plain sphere. Above that the reach is an ellipsoid stretched along the normal the
	* curve was drawn against, so a strand keeps reading the curve it grew from as it rises instead of
	* leaving the field one radius up and falling back to Fallback Direction.
	*
	* This rather than a bigger radius, because a bigger radius also reaches further across the
	* surface and blends neighbouring strokes into one another. Set it so the radius times the scale
	* covers the longest strand being grown.
	*
	* Costs performance: the acceleration grid is sized by the furthest reach, so raising this puts
	* more curve points in every cell the query visits.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "1.0", UIMin = "1.0", UIMax = "10.0"))
	float NormalReachScale = 1.0f;

	/**
	* How much a curve's thickness decides its say where curves overlap.
	*
	* Zero weighs every curve by distance alone, so a hairline crossing a heavy curve pulls the
	* direction as hard as it does. One makes the say proportional to the thickness drawn, which lets a
	* broad curve lay down the main flow and thin ones detail it.
	*
	* An exponent rather than a blend so that only the ratio between two thicknesses decides the
	* outcome, and the same difference in brush size reads the same whatever size they both are.
	*
	* Thickness is read where the sample falls, not per curve: pen pressure is a multiple of the brush
	* size, so a tapered end is genuinely thinner there and carries less than the body of the same curve.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0"))
	float ThicknessInfluence = 0.0f;

	/**
	* How far a curve may face away from the surface under a sample before it stops having a say,
	* as a dot product between the normal the curve was drawn against and the one under the sample.
	*
	* What keeps a drawing on the chest off the back. The two sides of a thin shape sit closer together
	* than the blend reaches, so without this they read as one.
	*
	* A weight, not a cutoff: a curve facing the wrong way fades out rather than being refused, and
	* where every curve in range faces the wrong way the least bad of them still answers. Refusing
	* them outright used to leave the fallback direction showing through, which on the crown of a head
	* reads as hair standing on end.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "-1.0", ClampMax = "1.0"))
	float NormalThreshold = 0.0f;

	/**
	* Lay the blended direction flat against the surface before returning it.
	*
	* Curves sit slightly off the surface on a shell, so their tangents carry a little of its curvature.
	* Flattening is what a groom wants, since a strand leaves along the surface; leave it off to keep
	* the slope the curve was drawn with.
	*
	* A curve drawn straight out from the surface instead of across it, as a mohawk is, has nothing
	* left once flattened, so it is returned unflattened rather than discarded. That keeps the drawing
	* rather than the fallback, but a curve merely steep is still flattened and still loses most of
	* its rise: turn this off where hair is meant to stand away from the surface.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput))
	bool bProjectToSurfaceTangent = true;

	/** Direction returned where no curve reached the sampled point. */
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput))
	FVector3f FallbackDirection = FVector3f::UpVector;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
