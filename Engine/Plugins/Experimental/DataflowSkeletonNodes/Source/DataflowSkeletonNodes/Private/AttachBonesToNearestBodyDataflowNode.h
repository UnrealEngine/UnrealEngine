// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"

#include "AttachBonesToNearestBodyDataflowNode.generated.h"

/** Which Base Skeleton bones an attach bone may be parented to. */
UENUM()
enum class EAttachBonesParentFilter : uint8
{
	/** Attach each bone near the closest bone of the Body Skeleton. */
	BodySkeleton UMETA(DisplayName = "Body Skeleton"),
	/** Attach each bone to the closest Base Skeleton bone whose name starts with Target Name Prefix. */
	NamePrefix   UMETA(DisplayName = "Name Prefix")
};

/**
 * Adds every bone of Bones to Attach to the Base Skeleton. Each added bone hangs directly from
 * one Base Skeleton bone, chosen by Parent Filter:
 *
 *  - Body Skeleton: the bone nearest the closest Body Skeleton bone. Use it to keep the added
 *    bones on the body and off the limbs.
 *  - Name Prefix: the closest bone whose name starts with Target Name Prefix (for example the
 *    spine_ bones from BoneNaming).
 *
 * Bones are matched by position, not name, so renaming bones earlier in the graph is fine.
 * The added bones keep their positions; links between them are not kept.
 *
 * Example: attach armor plates to a centipede's body without attaching any to a leg.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FAttachBonesToNearestBodyDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FAttachBonesToNearestBodyDataflowNode,
		"AttachBonesToNearestBody",
		"Skeleton",
		"Attach Append Bones Nearest Body Name Prefix Skeleton Parent Spine")

private:
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Base Skeleton"))
	FDataflowSkeleton BaseSkeleton;

	/** The body bones to attach near. Only used when Parent Filter is Body Skeleton. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DisplayName = "Body Skeleton",
		EditCondition = "ParentFilter == EAttachBonesParentFilter::BodySkeleton"))
	FDataflowSkeleton BodySkeleton;

	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Bones to Attach"))
	FDataflowSkeleton BonesToAttach;

	/** How to choose the bone each added bone hangs from. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	EAttachBonesParentFilter ParentFilter = EAttachBonesParentFilter::BodySkeleton;

	/** Only Base Skeleton bones whose name starts with this text are used. Leave empty to use every bone. */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (EditCondition = "ParentFilter == EAttachBonesParentFilter::NamePrefix"))
	FString TargetNamePrefix = TEXT("spine_");

	/** Text added to the front of each added bone's name, so it doesn't clash with a Base Skeleton name. Leave empty to keep the names. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString BonePrefix = TEXT("armor_");

	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "BaseSkeleton", DisplayName = "Skeleton"))
	FDataflowSkeleton SkeletonOut;

public:
	FAttachBonesToNearestBodyDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};

