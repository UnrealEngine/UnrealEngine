// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityTestAnimInstance.h"

#include "Animation/AnimNodeBase.h"
#include "BonePose.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimParityTestAnimInstance)

FAnimParityTestAnimInstanceProxy::FAnimParityTestAnimInstanceProxy(UAnimInstance* InAnimInstance)
	: FAnimInstanceProxy(InAnimInstance)
{
}

void FAnimParityTestAnimInstanceProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);

	if (const UAnimParityTestAnimInstance* const TestInstance = Cast<UAnimParityTestAnimInstance>(InAnimInstance))
	{
		InjectedRotation = TestInstance->InjectedRotation;
		InjectedTranslation = TestInstance->InjectedTranslation;
		InjectedBoneIndex = TestInstance->InjectedBoneIndex;
	}
}

void FAnimParityTestAnimInstanceProxy::Update(float DeltaSeconds)
{
	Time += DeltaSeconds;
}

bool FAnimParityTestAnimInstanceProxy::Evaluate(FPoseContext& Output)
{
	constexpr double SwingSpeed = 3.0;
	constexpr double SwingAngleRadians = 0.5;

	Output.ResetToRefPose();
	for (const FCompactPoseBoneIndex BoneIndex : Output.Pose.ForEachBoneIndex())
	{
		const double Angle = FMath::Sin(Time * SwingSpeed + BoneIndex.GetInt()) * SwingAngleRadians;
		Output.Pose[BoneIndex].ConcatenateRotation(FQuat(FVector::UpVector, Angle));
	}

	if (InjectedBoneIndex != INDEX_NONE)
	{
		const FCompactPoseBoneIndex InjectedCompactIndex = Output.Pose.GetBoneContainer().MakeCompactPoseIndex(FMeshPoseBoneIndex(InjectedBoneIndex));
		if (InjectedCompactIndex.IsValid())
		{
			FTransform& Bone = Output.Pose[InjectedCompactIndex];
			Bone.SetRotation(InjectedRotation * Bone.GetRotation());
			Bone.AddToTranslation(InjectedTranslation);
		}
	}

	return true;
}

FAnimInstanceProxy* UAnimParityTestAnimInstance::CreateAnimInstanceProxy()
{
	return new FAnimParityTestAnimInstanceProxy(this);
}

void UAnimParityTestAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
	delete InProxy;
}
