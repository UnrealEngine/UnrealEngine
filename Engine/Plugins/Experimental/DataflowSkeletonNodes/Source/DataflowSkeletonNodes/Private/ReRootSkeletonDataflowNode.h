// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"

#include "ReRootSkeletonDataflowNode.generated.h"

UENUM()
enum class EReRootSkeletonMethod : uint8
{
	/** Picks the bone nearest the middle of the skeleton, judged mostly from above (height counts for little). Usually lands inside the body. */
	CenterMostBone UMETA(DisplayName = "Center-most Bone"),
	/** Uses the bone named in New Root Bone Name. */
	ByName         UMETA(DisplayName = "By Name"),
};

/**
 * Makes a different bone the root of the skeleton: the bone nearest the middle, or a bone you name.
 * The hierarchy is turned around so every bone hangs from the new root. No bone moves; only the
 * parent-child links change. Bones that are not connected to the new root are dropped, with a
 * warning.
 *
 * Use it when an earlier node picked a root you don't want (for example a foot) and you want the
 * pelvis, the chest, or another bone to be the root instead.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FReRootSkeletonDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FReRootSkeletonDataflowNode,
		"ReRootSkeleton",
		"Skeleton",
		"ReRoot Root Skeleton Hierarchy Restructure Reparent")

private:
	/** The skeleton to re-root. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Skeleton", DataflowIntrinsic))
	FDataflowSkeleton Skeleton;

	/** How to pick the new root: the bone nearest the middle, or a bone you name. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	EReRootSkeletonMethod RootSelectionMethod = EReRootSkeletonMethod::CenterMostBone;

	/** Name of the bone to make the root, in By Name mode. Must match exactly, including upper and lower case. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, EditCondition = "RootSelectionMethod == EReRootSkeletonMethod::ByName"))
	FString NewRootBoneName;

public:
	FReRootSkeletonDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};
