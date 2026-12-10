// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Curves/CurveFloat.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowSelection.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "DisplaceCurvePointsNode.generated.h"

/** How a sampled displacement is applied to the points of a curve. */
UENUM()
enum class EGroomCurveDisplaceMode : uint8
{
	/** Move every point by its own displacement. Strands stretch and compress. */
	OffsetPoints UMETA(DisplayName = "Offset Points"),

	/** Move every point, then walk root to tip restoring each segment to its rest length. Strands bend without changing length. */
	PreserveLength UMETA(DisplayName = "Preserve Length"),
};

/**
 * Displace the points of groom curves by a field sampled at their rest positions.
 * - a vector sampler displaces each point along the sampled vector
 * - a float sampler along the curve normal by the sampled scalar.
 * The displacement is scaled by Strength and by the Root Falloff curve, which defaults to pinning the roots so strands stay attached to the scalp.
 *
 * Only the point positions change, so per-vertex attributes such as kinematic and skin weights are preserved.
 * Skin weights transferred from a mesh are positional though, so displacing far enough to matter leaves them
 * stale and they are better re-transferred downstream.
 */
USTRUCT(meta = (Experimental, DataflowGroom))
struct FDisplaceCurvePointsDataflowNode : public FDataflowNode
{
	GENERATED_BODY()

	DATAFLOW_NODE_DEFINE_INTERNAL(FDisplaceCurvePointsDataflowNode, "DisplaceCurvePoints", "Groom", "Offset Deform Noise Sampler Curves Groom")

public:

	FDisplaceCurvePointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/** Managed array collection to be used to store data */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough = "Collection", DataflowRenderGroups = "Surface"))
	FManagedArrayCollection Collection;

	/** 
	 * Field sampled at each curve rest position.
	 * - a vector sampler displaces along the sampled vector
	 * - a float sampler along the curve normal
	*/
	UPROPERTY(EditAnywhere, Category = "Displacement", meta = (DataflowInput, DisplayName = "Sampler"))
	FDataflowSamplerTypes Sampler;

	/** Curve selection to focus the displacement spatially */
	UPROPERTY(meta = (DataflowInput, DisplayName = "Curve Selection"))
	FDataflowCurveSelection CurveSelection;

	/** Multiplier applied to the sampled displacement. A value of zero leaves the collection untouched */
	UPROPERTY(EditAnywhere, Category = "Displacement", meta = (DataflowInput, DisplayName = "Strength"))
	float Strength = 1.0f;

	/** How the sampled displacement is applied to the points of a curve */
	UPROPERTY(EditAnywhere, Category = "Displacement", meta = (DisplayName = "Displace Mode"))
	EGroomCurveDisplaceMode DisplaceMode = EGroomCurveDisplaceMode::PreserveLength;

	/** Displacement weight along each curve */
	UPROPERTY(EditAnywhere, Category = "Displacement", meta = (
		DisplayName = "Root Falloff", 
		ViewMinInput = "0.0", ViewMaxInput = "1.0", ViewMinOutput = "0.0", ViewMaxOutput = "1.0", 
		TimeLineLength = "1.0", XAxisName = "Curve Coordinate (0,1)", YAxisName = "Displacement weight", 
		ToolTip = "This curve scales the displacement from root to tip. \n The X axis range is [0,1], 0 mapping the root and 1 the tip. \n Keeping the root at 0 stops the strands detaching from the scalp"
		))
	FRuntimeFloatCurve RootFalloff;

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

};
