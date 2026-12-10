// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Engine/SkeletalMesh.h"

#include "AttachBonesAtMeshIntersectionsDataflowNode.generated.h"

/**
 * Adds an attachment's bones to a base skeleton where the two meshes touch. The output starts
 * as the Base Mesh skeleton. For each separate piece (island) of the Attach Mesh, the node adds
 * one new bone at the point closest to the base mesh, parented to the nearest base bone. The
 * attach mesh's own bones then go under that piece's new bone, keeping their parenting within
 * the piece. Attach bone names are kept, so the attach mesh's skin weights stay valid; a name
 * that is already taken gets _2, _3, ...
 *
 * Needs editor mesh data, so it returns only the base skeleton in a cooked build.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FAttachBonesAtMeshIntersectionsDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FAttachBonesAtMeshIntersectionsDataflowNode,
		"AttachBonesAtMeshIntersections",
		"Skeleton",
		"Attach Bones Mesh Intersection Island Skeleton Surface")

private:
	/** The mesh to attach to. Its skeleton is the start of the output. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Base Mesh"))
	TObjectPtr<USkeletalMesh> BaseMesh = nullptr;

	/** The mesh being attached, such as armor or a backpack. Its bones are added to the output. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Attach Mesh"))
	TObjectPtr<USkeletalMesh> AttachMesh = nullptr;

	/** Name start for the new contact bones, which are numbered: intersect_01, intersect_02, ... */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString BonePrefix = TEXT("intersect_");

	/**
	 * Pieces of the attach mesh farther than this from the base mesh are skipped, along with
	 * their bones. Use it to ignore stray geometry that does not touch the base. 0 = no limit.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, ClampMin = "0.0"))
	float MaxDistance = 0.f;

	/** The base skeleton with the contact bones and attach bones added. */
	UPROPERTY(meta = (DataflowOutput, DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FAttachBonesAtMeshIntersectionsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
