// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EvaluationVM/EvaluationTask.h"
#include "Graph/AnimNext_LODPose.h"
#include "AnimNextStats.h"

#include "PushPose.generated.h"

DECLARE_CYCLE_STAT_EXTERN(TEXT("AnimNext Task: PushPose"), STAT_AnimNext_Task_PushPose, STATGROUP_AnimNext, ANIMNEXTANIMGRAPH_API);

USTRUCT()
struct ANIMNEXTANIMGRAPH_API FAnimNextPushPoseTask : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FAnimNextPushPoseTask)

	FAnimNextPushPoseTask() = default;
	FAnimNextPushPoseTask(const FAnimNextGraphLODPose* InGraphPose);

	static FAnimNextPushPoseTask Make(const FAnimNextGraphLODPose* InGraphPose);

	virtual void Execute(UE::AnimNext::FEvaluationVM& VM) const override;

	FAnimNextPushPoseTask& operator=(const FAnimNextPushPoseTask& Other);

	const FAnimNextGraphLODPose* GraphPose = nullptr;
};