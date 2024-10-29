// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNode_EvaluationNotifies.h"
#include "AnimNotifyState_Alignment.generated.h"

UCLASS(BlueprintType, DisplayName="Alignment")
class UNotifyState_Alignment : public UAnimNotifyState
{
	GENERATED_BODY()
	
	public:

	UPROPERTY(EditAnywhere, Category = Properties)
	FBoneReference AlignBone;
	
	UPROPERTY(EditAnywhere, Category = Properties)
	FTransform AlignOffset;

	UPROPERTY(EditAnywhere, Category = Properties)
	FName TransformName;
};

USTRUCT()
struct FAlignmentNotifyInstance : public FEvaluationNotifyInstance
{
	GENERATED_BODY()

	virtual void Start(const UAnimSequenceBase* AnimationAsset) override;
	virtual void Update(const UAnimSequenceBase* AnimationAsset, float CurrentTime, float DeltaTime,
		FTransform& RootBoneTransform, const TMap<FName, FTransform>& NamedTransforms, FComponentSpacePoseContext& Output, TArray<FBoneTransform>& OutBoneTransforms) override;

	FBoneReference AlignBone;
};