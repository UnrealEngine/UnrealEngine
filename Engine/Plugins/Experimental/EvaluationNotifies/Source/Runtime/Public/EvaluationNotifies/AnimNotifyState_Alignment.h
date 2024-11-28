// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNode_EvaluationNotifies.h"
#include "AnimNotifyState_Alignment.generated.h"

UENUM()
enum class EAlignmentWeightCurveType
{
	FromRootMotion,
	Linear,
	EaseIn,
	EaseOut,
	EaseInOut
};

UENUM()
enum class EAlignmentPredictionMode
{
	// Root Motion data from the AnimSequence will be used to predict the animated target transform, 
	RootMotion,
	// A Bone in the AnimSequence has been animated to represent the target transform
	AlignBone,
	// Warping will be applied every frame without considering the future movement in the AnimSequence
	None,
};

UCLASS(BlueprintType, DisplayName="Alignment")
class UNotifyState_Alignment : public UAnimNotifyState
{
	GENERATED_BODY()
	
	public:
	
	// Curve used to control the rate at which we blend into alignment
	UPROPERTY(EditAnywhere, Category = Properties)
	EAlignmentWeightCurveType WeightCurve = EAlignmentWeightCurveType::FromRootMotion;
	
	// Named transform to align to
    UPROPERTY(EditAnywhere, Category = Properties)
    FName TransformName;

	// Offset from Root (or AlignBone) to Align to the target transform
	UPROPERTY(EditAnywhere, Category = Properties)
	FTransform AlignOffset;

	// Method for predicting how the animation will move the character relative to the alignment target
	UPROPERTY(EditAnywhere, Category = Properties)
	EAlignmentPredictionMode PredictionMode;

	// Time in seconds after the end of the NotifyState when the root should be in alignment with the target (warping will happen over the notify duration, non-warped root motion will complete the alignment)
	UPROPERTY(EditAnywhere, Category = Properties, meta = (EditCondition = "PredictionMode == EAlignmentPredictionMode::RootMotion"))
	float PostNotifyTargetTime = 0.f;

	// Bone to Align to target transform
	UPROPERTY(EditAnywhere, Category = Properties, meta = (EditCondition = "PredictionMode == EAlignmentPredictionMode::AlignBone"))
	FBoneReference AlignBone;

	
};

USTRUCT()
struct FAlignmentNotifyInstance : public FEvaluationNotifyInstance
{
	GENERATED_BODY()

	virtual void Start(const UAnimSequenceBase* AnimationAsset) override;
	virtual void Update(const UAnimSequenceBase* AnimationAsset, float CurrentTime, float DeltaTime,
		FTransform& RootBoneTransform, const TMap<FName, FTransform>& NamedTransforms, FComponentSpacePoseContext& Output, TArray<FBoneTransform>& OutBoneTransforms) override;
	
	
	float GetWeightThisFrame(float CurrentTime, float DeltaTime);

	float PreviousCurveWeight = 0.0;
	FBoneReference AlignBone;
	float PostNotifyTargetTime = 0.f;
	EAlignmentPredictionMode PredictionMode;
	EAlignmentWeightCurveType WeightCurve;
};