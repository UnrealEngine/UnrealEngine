// Copyright Epic Games, Inc. All Rights Reserved.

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
	* How far from a curve, in centimetres, a sample still picks up its direction.
	* A plain world space distance, so it means the same wherever on the model the sample lands.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.1", UIMax = "100.0", Units = "cm"))
	float FalloffRadius = 10.0f;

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
	* How far a curve may face away from the surface under a sample before it stops contributing,
	* as a dot product between the normal the curve was drawn against and the one under the sample.
	*
	* What keeps a drawing on the chest off the back. The two sides of a thin shape sit closer together
	* than the falloff radius, so without this they read as one. Minus one takes every nearby curve,
	* which is the right choice when sampling well off the surface, as a grown strand does.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "-1.0", ClampMax = "1.0"))
	float NormalThreshold = 0.0f;

	/**
	* Lay the blended direction flat against the surface before returning it.
	*
	* Curves sit slightly off the surface on a shell, so their tangents carry a little of its curvature.
	* Flattening is what a groom wants, since a strand leaves along the surface; leave it off to keep
	* the slope the curve was drawn with.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput))
	bool bProjectToSurfaceTangent = true;

	/** Direction returned where no curve reached the sampled point. */
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput))
	FVector3f FallbackDirection = FVector3f::UpVector;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
