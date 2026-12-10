// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowCore.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "ChaosFleshComputeInteriorBoneWeightsNode.generated.h"

/**
 * Gives every tetrahedron vertex without bone weights (e.g. interior vertices after a surface weight transfer) the harmonic interpolation of
 * the existing weights over its tetrahedral mesh component, so everything bound to the tetrahedra (e.g. muscle streamlines) follows the skeleton.
 */
USTRUCT(meta = (DataflowFlesh))
struct FComputeInteriorBoneWeightsNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FComputeInteriorBoneWeightsNode, "ComputeInteriorBoneWeights", "Flesh", "")

public:
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** Conjugate gradient iterations per bone and tetrahedral mesh component. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "1"))
	int32 MaxIterations = 500;

	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "0"))
	float Tolerance = 1.e-6f;

	/** Bone influences kept per filled vertex (strongest first, renormalized). */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "1"))
	int32 MaxInfluences = 4;

	/** Influences below this weight are dropped before renormalizing. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "0", ClampMax = "1"))
	float MinWeight = 1.e-3f;

	FComputeInteriorBoneWeightsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid())
		: FDataflowNode(InParam, InGuid)
	{
		RegisterInputConnection(&Collection);
		RegisterOutputConnection(&Collection, &Collection);
	}

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
