// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Dataflow/DataflowMedialSkeleton.h"

#include "CombineSkeletonsDataflowNode.generated.h"

/** How the node finds the separate limbs in Skeleton B. */
UENUM()
enum class ECombineSkeletonsConnectivity : uint8
{
	/** Each separate bone chain in Skeleton B is one limb. If a Medial Skeleton is connected, its shape decides which bones belong to which limb. Works in any orientation. */
	BySkeletonHierarchy UMETA(DisplayName = "By Skeleton Hierarchy"),
	/** Ignore Skeleton B bones close to the body's center line (X = 0); each group of connected bones left over is one limb. Only for legs that stick out sideways, along X. */
	ByAxisThreshold     UMETA(DisplayName = "By Axis Threshold")
};

/**
 * Combines a body skeleton (Skeleton A) with a skeleton of limbs - legs, antennae, mandibles -
 * (Skeleton B) into one skeleton. Each limb is attached to the closest body bone, at the limb
 * bone nearest the body.
 *
 * With Pair Legs Across Body Axis on, a left and a right leg at about the same place along the
 * body are attached to the same body bone, so legs come out in matching pairs.
 *
 * Limb bone names get Bone Prefix B added to the front so they don't clash with body bone names.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FCombineSkeletonsDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FCombineSkeletonsDataflowNode,
		"CombineSkeletons",
		"Skeleton",
		"Combine Skeletons Body Legs Antennae Merge Centipede")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton A"))
	FDataflowSkeleton SkeletonA;

	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton B"))
	FDataflowSkeleton SkeletonB;

	/**
	 * Optional. The medial skeleton of the limbs mesh. Only used to tell which Skeleton B bones
	 * belong to which limb (By Skeleton Hierarchy mode); bone positions and names still come from
	 * Skeleton B.
	 */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DisplayName = "Medial Skeleton (for B's connectivity)"))
	FDataflowMedialSkeleton MedialSkeletonB;

	/** How to find the separate limbs in Skeleton B. By Skeleton Hierarchy suits most cases; By Axis Threshold is only for legs that stick out sideways, along X. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	ECombineSkeletonsConnectivity ConnectivityMode = ECombineSkeletonsConnectivity::BySkeletonHierarchy;

	/** Text added to the front of every limb bone name, so it doesn't clash with a body bone name. Leave empty to keep the names. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString BonePrefixB = TEXT("leg_");

	/** By Axis Threshold only. Limb bones closer than this to the center line (X = 0) are ignored. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, ClampMin = "0.0",
		EditCondition = "ConnectivityMode == ECombineSkeletonsConnectivity::ByAxisThreshold"))
	float BodyAxisThreshold = 1.0f;

	/** By Axis Threshold only. Links between limb bones longer than this are cut, which can split two limbs apart. 0 = no limit. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, ClampMin = "0.0",
		EditCondition = "ConnectivityMode == ECombineSkeletonsConnectivity::ByAxisThreshold"))
	float MaxEdgeLength = 0.0f;

	/** Attach a left and a right leg at about the same place along the body to the same body bone, so legs come out in pairs. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput))
	bool bPairLegsAcrossBodyAxis = true;

	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "SkeletonA", DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FCombineSkeletonsDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};
