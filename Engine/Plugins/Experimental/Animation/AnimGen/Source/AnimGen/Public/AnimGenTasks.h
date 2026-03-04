// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EvaluationVM/EvaluationTask.h"

#include "AnimDatabasePose.h"

#include "AnimGenTasks.generated.h"

#define UE_API ANIMGEN_API

/**
 * FAnimGenPushPoseFromPoseState
 *
 * Pushes a pose to the stack from the given AnimDatabase pose state object
 */
USTRUCT()
struct FAnimGenPushPoseFromPoseState : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FAnimGenPushPoseFromPoseState)

	// Make a FAnimGenPushPoseFromPoseState task
	static UE_API FAnimGenPushPoseFromPoseState Make(
		const FAnimDatabasePoseState& PoseState,
		const TArrayView<const FName> CurveAttributes,
		const TArrayView<const FName> AttributeNames,
		const TArrayView<const FName> BoneNames);

	// Task entry point
	UE_API virtual void Execute(UE::UAF::FEvaluationVM& VM) const override;

	/** Names of the attribute to output as curves */
	TArray<FName, TInlineAllocator<32>> CurveAttributes;

	/** Names of all of the attributes in the AutoEncoder */
	TArray<FName, TInlineAllocator<32>> AttributeNames;

	/** PoseState to output */
	FAnimDatabasePoseState PoseState;

	/** Names of all the bones in the AutoEncoder */
	TArray<FName> BoneNames;
};

#undef UE_API