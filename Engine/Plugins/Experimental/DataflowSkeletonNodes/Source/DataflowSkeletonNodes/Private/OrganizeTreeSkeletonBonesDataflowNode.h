// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"

#include "OrganizeTreeSkeletonBonesDataflowNode.generated.h"

/**
 * Rebuilds the parenting of a branching skeleton, such as a tree or plant, from bone positions
 * alone. Starting at the root, each bone is parented to the nearest bone that is closer to the
 * root than it is, so branches always grow outward and never jump across to a neighboring
 * branch. The existing parenting is ignored. Bone names and world positions are kept.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FOrganizeTreeSkeletonBonesDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FOrganizeTreeSkeletonBonesDataflowNode,
		"OrganizeTreeSkeletonBones",
		"Skeleton",
		"Organize Tree Skeleton Bones Hierarchy Rebuild Reparent Branches")

private:
	/** The skeleton to reorganize. A disabled node passes it through unchanged. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Skeleton", DataflowIntrinsic))
	FDataflowSkeleton Skeleton;

	/** Optional. The bone to use as the root. If empty or not found, the lowest bone is used. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput))
	FName RootBoneName = NAME_None;

public:
	FOrganizeTreeSkeletonBonesDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
