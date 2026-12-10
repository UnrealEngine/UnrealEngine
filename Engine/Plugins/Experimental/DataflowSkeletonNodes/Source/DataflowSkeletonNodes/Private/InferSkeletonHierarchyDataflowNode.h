// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Engine/SkeletalMesh.h"

#include "InferSkeletonHierarchyDataflowNode.generated.h"

/**
 * Rebuilds a skeleton's parenting from bone positions. Use it when a skeletal mesh has a flat
 * or wrong hierarchy, for example every bone parented to the first bone. The node picks a
 * central hub bone as the root, then grows the hierarchy outward from it: each bone is
 * parented to the nearest bone already placed, so limbs run away from the hub. Bone names are
 * kept; only the parenting changes.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FInferSkeletonHierarchyDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FInferSkeletonHierarchyDataflowNode,
		"InferSkeletonHierarchy",
		"Skeleton",
		"Infer Skeleton Hierarchy Parent Rebuild Reparent MST")

private:
	/** The skeletal mesh whose bones are re-parented. The mesh itself is not changed. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeletal Mesh"))
	TObjectPtr<USkeletalMesh> SkeletalMeshIn = nullptr;

	/**
	 * How the hub (root) bone is chosen. 0 picks the bone with the most bones close around it,
	 * which suits creatures with limbs coming out of one body. 1 picks the bone nearest the
	 * center of all bones. 0.5 blends both and is a good start.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (DataflowInput, ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float CentralityBias = 0.5f;

	/**
	 * How strongly limbs attach straight to the hub. Lower values make limbs attach to the hub
	 * instead of to each other. 1 means no preference, which can chain one leg onto the next on
	 * symmetric creatures. 0.5 is a good start.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (DataflowInput, ClampMin = "0.01", ClampMax = "1.0", UIMin = "0.01", UIMax = "1.0"))
	float HubConnectionBias = 0.5f;

	/** The bones with their new parenting. */
	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FInferSkeletonHierarchyDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
