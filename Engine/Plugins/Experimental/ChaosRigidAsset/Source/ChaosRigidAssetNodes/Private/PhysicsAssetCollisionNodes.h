// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoneSelection.h"
#include "PhysicsAssetDataflowState.h"
#include "RigidDataflowNode.h"

#include "PhysicsAssetCollisionNodes.generated.h"

namespace UE::Dataflow
{
	void RegisterPhysicsAssetCollisionNodes();
}

/**
 * Disable collision between bodies that overlap in the reference pose of the mesh
 * Overlapping bodies would otherwise push each other apart as soon as the simulation starts
 * Constrained bodies already have their collision disabled when the asset is built, so they do not need to be handled here
 */
USTRUCT()
struct FDataflowDisableOverlappingBodiesCollision : public FRigidDataflowNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowDisableOverlappingBodiesCollision, "Disable Collision Between Overlapping Bodies", "PhysicsAsset", "Physics Asset Disable Collision Overlap Overlapping Bodies Pairs Filter")

public:

	FDataflowDisableOverlappingBodiesCollision(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "State"))
	FPhysicsAssetDataflowState State;

	/** Optional selection, only the pairs with at least one body on a selected bone are tested */
	UPROPERTY(meta = (DataflowInput))
	FRigidAssetBoneSelection Selection;

	/** Bodies closer than this distance in cm are also considered overlapping */
	UPROPERTY(EditAnywhere, Category = "Overlap", meta = (ClampMin = 0.0, Units = "cm"))
	float Margin = 0.0f;

	/**
	 * Only disable collision between bodies that are at most this many bones apart in the hierarchy (0 means no limit)
	 * use it to keep collision between distant bodies that happen to touch in the reference pose, like the hands and the thighs
	 */
	UPROPERTY(EditAnywhere, Category = "Overlap", meta = (ClampMin = 0))
	int32 MaxBoneDistance = 0;
};
