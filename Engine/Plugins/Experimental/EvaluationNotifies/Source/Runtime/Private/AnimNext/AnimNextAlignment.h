// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNext/EvaluationNotifiesTrait.h"
#include "AnimNextAlignment.generated.h"

struct FAlignmentWarpCurve;

struct AlignmentAnimTrajectoryData
{
	FTransform TargetTransform;
	TArray<FTransform> Trajectory;
	TArray<float> TranslationCurve;
	TArray<float> RotationCurve;
};


USTRUCT()
struct FEvaluationNotify_AlignmentInstance : public FEvaluationNotify_BaseInstance
{
	GENERATED_BODY()
	virtual void Start() override;
   	virtual void Update(UE::AnimNext::FEvaluationNotifiesTrait::FInstanceData& InstanceData, UE::AnimNext::FEvaluationVM& VM) override;
	
	float GetWeight(float Time, const FAlignmentWarpCurve& WarpCurve) const; 

	FBoneReference AlignBone;
	bool bFirstFrame = true;
	float ActualStartTime = 0;
	float PreviousFrame = 0;

	FTransform StartingRootTransform;
	FTransform TargetTransform;
	
	FQuat FilteredSteeringTarget = FQuat::Identity;
	FQuaternionSpringState TargetSmoothingState;

	TArray<FTransform> WarpedTrajectory;
	AlignmentAnimTrajectoryData AnimTrajectoryData;
};