// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "UObject/ObjectMacros.h"

#include "ChaosDeformableBakeInverseMuscleActivationNode.generated.h"

/**
* Bakes the data the animation-side inverse muscle activation needs to run from bones only, so it never reads the volumetric vertices at runtime:
* per streamline point bone weights (the parent tetrahedron vertex bone weights interpolated through the "MuscleStreamlines" bindings),
* per bone dynamic mass and rest center of mass (kinematic vertices excluded), and a validation of the per-muscle animation curve names.
* Place it after ComputeFiberStreamline, the bone weights and the vertex masses are authored.
*/
USTRUCT(meta = (Experimental, DataflowDeformable))
struct FChaosDeformableBakeInverseMuscleActivationNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosDeformableBakeInverseMuscleActivationNode, "BakeInverseMuscleActivation", "Deformable", "Bake Inverse Muscle Activation")

public:
	FChaosDeformableBakeInverseMuscleActivationNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

	/** Flesh collection to write the bake data onto. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** Maximum number of bone influences kept per streamline point; the strongest are kept and renormalized to sum to 1. */
	UPROPERTY(EditAnywhere, Category = "Skinning", meta = (ClampMin = "1", UIMax = "8"))
	int32 MaxBoneInfluences = 4;
};
