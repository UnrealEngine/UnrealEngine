// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/StrokeField/DataflowStrokeViews.h"
#include "UObject/ObjectPtr.h"

#include "DataflowStrokeFieldSamplerNode.generated.h"

class UDataflowMesh;

/**
* Turns a set of drawings into a field.
*
* Blends the views by how squarely each one's camera faced the surface at the sampled point, so a
* drawing contributes where it was made and fades out where it was edge on. Param is the normalized
* arc length along the nearest stroke, which is what lets a gradient curve with the garment instead
* of being cut by a plane the way a world space linear gradient is.
*
* One sampler serves a whole chain of StrokeView nodes: the blend has a single set of settings
* rather than one per drawing.
*/
USTRUCT(meta = (Experimental, Icon = "Icons.EyeDropper"))
struct FDataflowStrokeFieldSamplerNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowStrokeFieldSamplerNode, "StrokeFieldSampler", "Samplers", "Doodle Draw Stroke Direction Guide Groom Fiber Flow")

public:
	FDataflowStrokeFieldSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/** Every drawing to blend, accumulated by a chain of StrokeView nodes. */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	FDataflowStrokeViews Views;

	/**
	* Surface the strokes are lifted onto. Also decides which view wins where they overlap.
	* Without it every view contributes equally and directions stay in the plane they were drawn in.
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

	/** Normalized arc length along the nearest stroke. */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowFloatSampler Param;

	/**
	* How far from a stroke, in centimetres, a sample still picks up its direction.
	*
	* Measured in world space on the plane through the sample, so it means the same distance on the
	* model wherever the sample lands, however far that was from the camera the drawing was made with.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.1", UIMax = "100.0", Units = "cm"))
	float FalloffRadius = 10.0f;

	/** Exponent on the surface facing term. Higher values make each view win over a narrower band. */
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "0.0", UIMax = "16.0"))
	float FacingPower = 2.0f;

	/**
	* How much a stroke's thickness decides its say where strokes overlap.
	*
	* Zero weighs every stroke by distance alone, so a hairline crossing a heavy stroke pulls the
	* direction as hard as it does. One makes the say proportional to the thickness drawn, which lets
	* a broad stroke lay down the main flow and thin ones detail it.
	*
	* An exponent rather than a blend so that only the ratio between two thicknesses decides the
	* outcome, and the same difference in brush size reads the same whatever size they both are.
	* Past one it exaggerates, which goes out of hand quickly and is left off the slider.
	*
	* Thickness is read where the sample falls, not per stroke: pen pressure is a multiple of the
	* brush size, so a tapered end is genuinely thinner there and carries less than the body of the
	* same stroke.
	*
	* Applies to weight and arc length as well as direction, so a stroke that wins a point wins it
	* outright rather than handing over the direction while another stroke's pressure bleeds in.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0"))
	float ThicknessInfluence = 0.0f;

	/**
	* How far from the surface, in centimetres, the facing test keeps being applied.
	*
	* Facing works off the nearest triangle's normal, which only stands in for visibility while the
	* sample is on the surface. Sampling further out, as a growing strand does, the nearest triangle
	* wanders onto the side of the head and starts rejecting drawings that plainly do cover the
	* point. Past this distance the test fades out and occlusion decides instead.
	*
	* Zero applies facing at any distance, which is the right choice when sampling only on the surface.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.0", UIMax = "50.0", Units = "cm"))
	float FacingFalloffDistance = 5.0f;

	/**
	* Refuse a drawing where the surface stands between the sample and the camera it was made from.
	*
	* Facing alone only rules out surface turned away from the camera, which is the same thing as
	* hidden on a convex shape but not on one that overlaps itself: without this, a stroke drawn over
	* an ear is also picked up by the skull behind it.
	*
	* Only the Surface input can occlude, so anything else in the scene is ignored. Costs a ray cast
	* per drawing per sample, and only for drawings that have a stroke near the sample to begin with.
	*/
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput))
	bool bTestOcclusion = true;

	/** Direction returned where no view saw the sampled point. */
	UPROPERTY(EditAnywhere, Category = "Sampling", meta = (DataflowInput))
	FVector3f FallbackDirection = FVector3f::UpVector;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
