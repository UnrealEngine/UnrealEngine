// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Engine/SkeletalMesh.h"

#include "OrganizeTreeSkeletonDataflowNode.generated.h"

/**
 * Rebuilds the bone parenting of a branching skeletal mesh, such as a tree or plant, from bone
 * positions alone. Starting at the root, each bone is parented to the nearest bone that is closer
 * to the root than it is, so branches always grow outward and never jump across to a neighboring
 * branch. The existing parenting is ignored. Bone names, world positions and skin weights are kept.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FOrganizeTreeSkeletonDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FOrganizeTreeSkeletonDataflowNode,
		"OrganizeTreeSkeleton",
		"Skeleton",
		"Organize Tree Skeleton Hierarchy Rebuild Reparent Branches")

private:
	/** The skeletal mesh to reorganize. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "SkeletalMesh", DataflowIntrinsic, DisplayName = "Skeletal Mesh"))
	TObjectPtr<USkeletalMesh> SkeletalMesh = nullptr;

	/** Optional. The bone to use as the root. If empty or not found, the lowest bone is used. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput))
	FName RootBoneName = NAME_None;

public:
	FOrganizeTreeSkeletonDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
