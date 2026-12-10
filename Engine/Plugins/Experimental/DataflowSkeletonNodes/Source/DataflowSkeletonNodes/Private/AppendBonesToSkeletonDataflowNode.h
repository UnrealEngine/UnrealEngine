// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"

#include "AppendBonesToSkeletonDataflowNode.generated.h"

/** How the added bones are parented into the base skeleton. */
UENUM()
enum class EAppendBonesAttachMode : uint8
{
	/** Each added bone is parented to the nearest base bone. The added bones' own parenting is dropped. */
	NearestBoneFlat              UMETA(DisplayName = "Nearest Base Bone (Flat)"),
	/** Each added bone is parented to the base skeleton's root. The added bones' own parenting is dropped. */
	RootFlat                     UMETA(DisplayName = "Base Root (Flat)"),
	/** The added skeleton's root is dropped and its children go under the base root. All other parenting is kept. */
	PreserveHierarchyUnderRoot   UMETA(DisplayName = "Preserve Hierarchy Under Base Root")
};

/**
 * Adds the bones of one skeleton (Bones to Attach) to another (Base Skeleton). The base bones
 * are kept as they are. Attach Mode sets where the added bones are parented. Added bones keep
 * their world positions, get Bone Prefix in front of their names, and get _2, _3, ... if a
 * name is already taken.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FAppendBonesToSkeletonDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FAppendBonesToSkeletonDataflowNode,
		"AppendBonesToSkeleton",
		"Skeleton",
		"Append Attach Combine Merge Skeleton Bones Parent")

private:
	/** The skeleton to add bones to. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Base Skeleton"))
	FDataflowSkeleton BaseSkeleton;

	/** The bones to add. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Bones to Attach"))
	FDataflowSkeleton BonesToAttach;

	/** Text added in front of each added bone's name, to keep names unique. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString BonePrefix = TEXT("attached_");

	/** How the added bones are parented into the base skeleton. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	EAppendBonesAttachMode AttachMode = EAppendBonesAttachMode::NearestBoneFlat;

	/** The base skeleton with the added bones. */
	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "BaseSkeleton", DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FAppendBonesToSkeletonDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
