// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowPoints.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "GenerateCurvesFromPointsNode.generated.h"

/**
 * Build a groom-compatible curve collection by extruding a straight strand from every input point.
 * The extrusion direction comes from either a per-point Vector3 attribute on the input Points (default name: "Normal") or a vector sampler (priority to the sampler is it is connected)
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

	/** Sampler to get the extrusion direction from. Will be used in priority over the NormalAttribute property if connected */
	UPROPERTY(EditAnywhere, Category = "Direction", meta = (DataflowInput))
	FDataflowVectorSampler NormalSampler;

	/** Name of the Vector3 attribute on the input Points that provides the extrusion direction. Ignored if the NormalSampler is connected */
	UPROPERTY(EditAnywhere, Category = "Direction", meta = (DataflowInput))
	FString NormalAttribute = FString(TEXT("Normal"));

	/** World length of each extruded curve. */
	UPROPERTY(EditAnywhere, Category = "Curve", meta = (DataflowInput, ClampMin = "0.0", UIMin = "0.0", DisplayName = "Length"))
	float Length = 10.f;

	/** Name of the float attribute on the input Points that provides the length mask. the Length property is then modulated by the map */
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
