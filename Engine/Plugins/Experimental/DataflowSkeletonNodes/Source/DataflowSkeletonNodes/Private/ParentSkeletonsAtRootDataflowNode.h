// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"

#include "ParentSkeletonsAtRootDataflowNode.generated.h"

/**
 * Joins two skeletons into one: the Child Skeleton's root is attached under the Parent Skeleton's
 * root, or under the bone named in Parent Bone Name. No bone moves.
 *
 * Typical use: name two skeletons with BoneNaming, then join them here.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FParentSkeletonsAtRootDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FParentSkeletonsAtRootDataflowNode,
		"ParentSkeletonsAtRoot",
		"Skeleton",
		"Parent Skeletons Root Combine Attach Merge Hierarchy")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Parent Skeleton"))
	FDataflowSkeleton ParentSkeleton;

	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Child Skeleton"))
	FDataflowSkeleton ChildSkeleton;

	/** Bone in the Parent Skeleton to attach the Child Skeleton under. Leave empty to use the Parent Skeleton's root. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput))
	FString ParentBoneName;

	/**
	 * Text added to the front of every Child Skeleton bone name, for when both skeletons use the
	 * same names (for example both have a 'pelvis'). Leave empty to keep the names.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString ChildBonePrefix;

	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "ParentSkeleton", DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FParentSkeletonsAtRootDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};
