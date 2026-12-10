// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowPoints.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "GenerateCurvesFromPointsNode.generated.h"

/**
 * Build a groom-compatible curve collection by growing a strand from every input point.
 * The direction a strand leaves its point in comes from either a per-point Vector3 attribute on the input Points (default name: "Normal") or a vector sampler (priority to the sampler is it is connected)
 *
 * With no Flow Sampler connected the strand is a straight extrusion along that direction.
 * Connecting one steers the strand as it grows, so the direction the hair leaves the surface in and
 * the direction it ends up flowing in are set separately.
  */
USTRUCT(meta = (Experimental, DataflowGroom))
struct FGenerateCurvesFromPointsDataflowNode : public FDataflowNode
{
	GENERATED_BODY()

	DATAFLOW_NODE_DEFINE_INTERNAL(FGenerateCurvesFromPointsDataflowNode, "GenerateCurvesFromPoints", "Groom", "Normal Sampler Hair Groom")

public:
	FGenerateCurvesFromPointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

	/** Groom-compatible collection to receive the generated curves. Passes through so downstream nodes can accumulate. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** Source points; one curve is extruded per point. */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Points"))
	FDataflowPoints Points;

	/** Sampler to get the direction the strand leaves its point in. Will be used in priority over the NormalAttribute property if connected */
	UPROPERTY(EditAnywhere, Category = "Direction", meta = (DataflowInput))
	FDataflowVectorSampler NormalSampler;

	/** Name of the Vector3 attribute on the input Points that provides the direction the strand leaves its point in. Ignored if the NormalSampler is connected */
	UPROPERTY(EditAnywhere, Category = "Direction", meta = (DataflowInput))
	FString NormalAttribute = FString(TEXT("Normal"));

	/**
	 * Field the strand is steered toward as it grows, sampled at each point along it.
	 * Leave it unconnected to extrude a straight strand along the root direction.
	 *
	 * The root direction decides how the hair leaves the surface and this decides where it goes, so
	 * a flow field lying flat along the surface still produces hair that lifts off it first.
	 */
	UPROPERTY(EditAnywhere, Category = "Flow", meta = (DataflowInput, DisplayName = "Flow Sampler"))
	FDataflowVectorSampler FlowSampler;

	/**
	 * How far the root direction is leaned toward the flow before the strand starts growing.
	 *
	 * Zero leaves the strand standing along the root direction and turning only as it grows. One
	 * starts it already lying along the flow, which leaves Steer Strength nothing left to do. Real
	 * hair rarely leaves the scalp perpendicular, so a little here reads as combed rather than planted.
	 */
	UPROPERTY(EditAnywhere, Category = "Flow", meta = (DataflowInput, ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", DisplayName = "Root Bias"))
	float RootBias = 0.0f;

	/**
	 * How far the tip has turned toward the flow, from 0 for not at all to 1 for lying along it.
	 *
	 * Applied in proportion to how far up the strand each point is, so the strand curves at a steady
	 * rate and the setting reads evenly across its range. Measured against the whole strand rather
	 * than per step, so changing Points Count resamples the same shape instead of bending it more.
	 */
	UPROPERTY(EditAnywhere, Category = "Flow", meta = (DataflowInput, ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", DisplayName = "Steer Strength"))
	float SteerStrength = 0.75f;

	/**
	 * Spread in how far each strand turns, as a fraction of Steer Strength. Zero turns it off.
	 *
	 * One draw per strand, so neighbours reach the flow at different rates. Hair that all turns at
	 * the same speed reads as a wig.
	 */
	UPROPERTY(EditAnywhere, Category = "Flow", meta = (DataflowInput, ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", DisplayName = "Steer Variation"))
	float SteerStrengthVariation = 0.0f;

	/** Seed for the steer variation. Drawn against each point's position, so adding points leaves the others alone. */
	UPROPERTY(EditAnywhere, Category = "Flow", meta = (DataflowInput, EditCondition = "SteerStrengthVariation > 0.0"))
	int32 RandomSeed = 0;

	/**
	 * Sampler giving each curve its world length, read at the point it grows from.
	 * Will be used in priority over the Length property if connected.
	 *
	 * A StrokeCurveSampler's Length output drives this straight from the drawing, so the same stroke
	 * sets both the flow and the cut. That output is the length left ahead along the curve, so a
	 * stroke drawn from the crown to the neck tapers rather than growing neck hair as long as the
	 * whole journey down to it.
	 */
	UPROPERTY(EditAnywhere, Category = "Curve", meta = (DataflowInput, DisplayName = "Length Sampler"))
	FDataflowFloatSampler LengthSampler;

	/** World length of each extruded curve. Ignored if the LengthSampler is connected */
	UPROPERTY(EditAnywhere, Category = "Curve", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.0", DisplayName = "Length"))
	float Length = 10.f;

	/** Name of the float attribute on the input Points that provides the length mask. The length is then modulated by the map, whether it came from the sampler or the property */
	UPROPERTY(EditAnywhere, Category = "Curve", meta = (DataflowInput))
	FString LengthMaskAttribute;

	/** Number of points per curve, evenly spaced from the source point along the normal. */
	UPROPERTY(EditAnywhere, Category = "Curve", meta = (DataflowInput, ClampMin = "2", UIMin = "2", DisplayName = "Points Count"))
	int32 NumPoints = 8;

	/** Geometry-group name written on the generated curves (grooms typically use "Guides" or "Strands"). */
	UPROPERTY(EditAnywhere, Category = "Curve", meta = (DisplayName = "Geometry Group"))
	FString GeometryGroupName = FString(TEXT("Guides"));

	/** Width of the ribbon extruded around each curve; controls the rendered strand thickness. */
	UPROPERTY(EditAnywhere, Category = "Curve", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.0", DisplayName = "Width"))
	float Thickness = 0.01f;
};
