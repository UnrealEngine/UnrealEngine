// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowFunctionProperty.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "ChaosDeformableInverseMuscleActivationJointsNode.generated.h"

/**
* One articulating joint for inverse muscle activation: the bone whose articulation the surrounding muscles must
* hold against gravity. Treated as 3-DOF in v1 (the full torque vector about the joint pivot must vanish).
*/
USTRUCT()
struct FInverseMuscleActivationJoint
{
	GENERATED_USTRUCT_BODY()

	/** Name of the bone (Transform group) acting as this joint. */
	UPROPERTY(EditAnywhere, Category = "Joints")
	FString BoneName;

	/** Whether this joint participates in the inverse activation solve. */
	UPROPERTY(EditAnywhere, Category = "Joints")
	bool bEnabled = true;
};

/**
* Anatomical attachment bones of one muscle for inverse muscle activation. A muscle acts only on the enabled joints between these bones.
* Muscles without an entry use the dominant skin bone of their origin/insertion vertex.
*/
USTRUCT()
struct FInverseMuscleActivationMuscleBones
{
	GENERATED_USTRUCT_BODY()

	/** Activation curve name of the muscle. */
	UPROPERTY(EditAnywhere, Category = "Muscle Bones")
	FString MuscleCurveName;

	/** Name of the bone (Transform group) the muscle originates on. Empty keeps the automatic bone. */
	UPROPERTY(EditAnywhere, Category = "Muscle Bones")
	FString OriginBoneName;

	/** Name of the bone (Transform group) the muscle inserts on. Empty keeps the automatic bone. */
	UPROPERTY(EditAnywhere, Category = "Muscle Bones")
	FString InsertionBoneName;
};

/**
* Marks which skeleton joints participate in inverse muscle activation by writing a per-bone
* "InverseDynamicsJointEnabled" flag onto the collection's Transform group. The deformable solver reads this flag
* (together with fiber streamlines and per-muscle peak isometric tension) to solve activations that hold the animated pose.
*/
USTRUCT(meta = (Experimental, DataflowDeformable))
struct FChaosDeformableInverseMuscleActivationJointsNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosDeformableInverseMuscleActivationJointsNode, "InverseMuscleActivationJoints", "Deformable", "Inverse Muscle Activation Joints")

public:
	FChaosDeformableInverseMuscleActivationJointsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

	/** Collection to write the per-bone joint-enabled flags onto. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** Click to populate the joint list with all bone names found in the collection's Transform group. */
	UPROPERTY(EditAnywhere, Category = "Joints", meta = (ButtonImage = "Icons.Import"))
	FDataflowFunctionProperty ImportBoneNames;

	/** Per-joint enable flags; only enabled joints contribute torque-equilibrium constraints. */
	UPROPERTY(EditAnywhere, Category = "Joints", DisplayName = "Joints")
	TArray<FInverseMuscleActivationJoint> Joints;

	/** Per-muscle origin/insertion bones; skin weights near joints often pick the wrong bone, so set these from anatomy. */
	UPROPERTY(EditAnywhere, Category = "Muscle Bones", DisplayName = "Muscle Bones")
	TArray<FInverseMuscleActivationMuscleBones> MuscleBones;
};
