// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Curves/CurveFloat.h"
#include "Dataflow/DataflowConnectionTypes.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowSelection.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "CurlCurvePointsNode.generated.h"

/** How the coil is fitted onto a curve. */
UENUM()
enum class EGroomCurveCurlMode : uint8
{
	/** Coil the strand where it lies, so the coil adds length and the strand ends up longer than it was. */
	OffsetPoints UMETA(DisplayName = "Offset Points"),

	/** Coil along a shorter span of the path so the strand keeps its length. The coil keeps the radius and the pitch that were authored and the tip pulls in instead. */
	PreserveLength UMETA(DisplayName = "Preserve Length"),
};

/**
* Curl the groom curves by wrapping their points onto a helix coiled around their own path
* Radius is how wide the coil is and Pitch how long one full turn is, both in world units,
* so we keep the same curl density on strands that do not have the same length
* The offset is scaled by the Root Falloff curve and by the optional weight map,
* and the falloff defaults to pinning the roots so the strands stay attached to the scalp
*
* Only the point positions are changed so the per vertex attributes like the kinematic and skin weights are preserved
* Skin weights transferred from a mesh are positional though, so a strong curl will leave them stale
* and it is better to transfer them again downstream
*/
USTRUCT(meta = (Experimental, DataflowGroom))
struct FCurlCurvePointsDataflowNode : public FDataflowNode
{
	GENERATED_BODY()

	DATAFLOW_NODE_DEFINE_INTERNAL(FCurlCurvePointsDataflowNode, "CurlCurvePoints", "Groom", "Curl Coil Helix Spiral Ringlet Deform Curves Groom")

public:

	FCurlCurvePointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/** Managed array collection to be used to store data */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough = "Collection", DataflowRenderGroups = "Surface"))
	FManagedArrayCollection Collection;

	/** Curve selection to focus the curl spatially */
	UPROPERTY(meta = (DataflowInput, DisplayName = "Curve Selection"))
	FDataflowCurveSelection CurveSelection;

	/** Radius of the coil in world units. A value of zero leaves the collection untouched */
	UPROPERTY(EditAnywhere, Category = "Curl", meta = (DataflowInput, DisplayName = "Radius", ClampMin = "0.0"))
	float Radius = 1.0f;

	/** Length of one full turn of the coil in world units, so a smaller pitch gives more turns on the same strand */
	UPROPERTY(EditAnywhere, Category = "Curl", meta = (DataflowInput, DisplayName = "Pitch", ClampMin = "0.0"))
	float Pitch = 5.0f;

	/** How the coil is fitted onto the points of a curve */
	UPROPERTY(EditAnywhere, Category = "Curl", meta = (DisplayName = "Curl Mode"))
	EGroomCurveCurlMode CurlMode = EGroomCurveCurlMode::PreserveLength;

	/** Curl weight along each curve */
	UPROPERTY(EditAnywhere, Category = "Curl", meta = (
		DisplayName = "Root Falloff",
		ViewMinInput = "0.0", ViewMaxInput = "1.0", ViewMinOutput = "0.0", ViewMaxOutput = "1.0",
		TimeLineLength = "1.0", XAxisName = "Curve Coordinate (0,1)", YAxisName = "Curl weight",
		ToolTip = "This curve scales the curl radius from root to tip. \n The X axis range is [0,1], 0 mapping the root and 1 the tip. \n Keeping the root at 0 stops the strands detaching from the scalp"
		))
	FRuntimeFloatCurve RootFalloff;

	/** Weight map scaling the curl radius on top of the root falloff. Every point is weighted at 1 when no map is given */
	UPROPERTY(EditAnywhere, Category = "Curl", meta = (DataflowInput, DisplayName = "Weights Attribute"))
	FCollectionAttributeKey WeightsAttribute;

	/** Seed of the per curve randomization */
	UPROPERTY(EditAnywhere, Category = "Randomization", meta = (DisplayName = "Seed"))
	int32 Seed = 0;

	/** Fraction of the radius randomly added or removed on every curve so the curls are not all the same width */
	UPROPERTY(EditAnywhere, Category = "Randomization", meta = (DisplayName = "Radius Variation", ClampMin = "0.0", ClampMax = "1.0"))
	float RadiusVariation = 0.0f;

	/** Fraction of the pitch randomly added or removed on every curve so the curls are not all wound at the same rate */
	UPROPERTY(EditAnywhere, Category = "Randomization", meta = (DisplayName = "Pitch Variation", ClampMin = "0.0", ClampMax = "1.0"))
	float PitchVariation = 0.0f;

	/** Start every curve at a random angle around its own path, otherwise all the curls coil in phase with each other */
	UPROPERTY(EditAnywhere, Category = "Randomization", meta = (DisplayName = "Randomize Phase"))
	bool bRandomizePhase = true;

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface
};
