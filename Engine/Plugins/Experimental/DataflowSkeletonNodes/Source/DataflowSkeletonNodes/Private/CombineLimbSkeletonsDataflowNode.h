// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Dataflow/DataflowMedialSkeleton.h"

#include "CombineSkeletonsDataflowNode.h"  // for ECombineSkeletonsConnectivity

#include "CombineLimbSkeletonsDataflowNode.generated.h"

/**
 * Combines two limb skeletons, such as legs and tentacles, under a new pelvis bone. Use it for
 * creatures with no body skeleton; for a body plus limbs, use CombineSkeletons. The pelvis is
 * placed at the center of the legs' bones (or the tentacles' if there are no legs), and every
 * limb is attached to it at the limb bone closest to the pelvis.
 *
 * Output names: the pelvis is Pelvis Bone Name, legs bones get Legs Bone Prefix, and tentacle
 * bones get Tentacles Bone Prefix in front of their names.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FCombineLimbSkeletonsDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FCombineLimbSkeletonsDataflowNode,
		"CombineLimbSkeletons",
		"Skeleton",
		"Combine Limb Skeletons Legs Tentacles Merge Pelvis")

private:
	/** The legs. A disabled node passes this through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Legs Skeleton"))
	FDataflowSkeleton LegsSkeleton;

	/** Optional. Medial skeleton of the legs mesh, used to tell the legs apart. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DisplayName = "Legs Medial Skeleton"))
	FDataflowMedialSkeleton LegsMedial;

	/** The tentacles (or a second set of limbs). */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Tentacles Skeleton"))
	FDataflowSkeleton TentaclesSkeleton;

	/** Optional. Medial skeleton of the tentacles mesh, used to tell the tentacles apart. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DisplayName = "Tentacles Medial Skeleton"))
	FDataflowMedialSkeleton TentaclesMedial;

	/** How separate limbs are found in each input. Same options as CombineSkeletons. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	ECombineSkeletonsConnectivity ConnectivityMode = ECombineSkeletonsConnectivity::BySkeletonHierarchy;

	/** Name of the new pelvis bone, which is the root of the output. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FName PelvisBoneName = TEXT("pelvis");

	/** Text added in front of each legs bone name. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString LegsBonePrefix = TEXT("leg_");

	/** Text added in front of each tentacle bone name. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString TentaclesBonePrefix = TEXT("tent_");

	/**
	 * Number of bones to give each unbranched leg. Longer legs lose their straightest joints;
	 * shorter legs get evenly spaced joints added. End bones are always kept, and a leg never
	 * goes below 2 bones. Branched legs are left as they are. 0 = leave legs as they are.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, ClampMin = "0"))
	int32 MaxJointsPerLeg = 0;

	/** Same as Max Joints Per Leg, for the tentacles. 0 = leave tentacles as they are. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, ClampMin = "0"))
	int32 MaxJointsPerTentacle = 0;

	/** By Axis Threshold only. Limb bones this close to the center line (X = 0) are removed. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, ClampMin = "0.0",
		EditCondition = "ConnectivityMode == ECombineSkeletonsConnectivity::ByAxisThreshold"))
	float BodyAxisThreshold = 1.0f;

	/** By Axis Threshold only. Limb bone links longer than this are cut. 0 = no limit. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput, ClampMin = "0.0",
		EditCondition = "ConnectivityMode == ECombineSkeletonsConnectivity::ByAxisThreshold"))
	float MaxEdgeLength = 0.0f;

	/** The pelvis with both limb groups under it. */
	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "LegsSkeleton", DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FCombineLimbSkeletonsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
