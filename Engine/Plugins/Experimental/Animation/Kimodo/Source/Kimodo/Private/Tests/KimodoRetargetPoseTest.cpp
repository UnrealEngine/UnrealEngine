// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimGenOfflineModule.h"
#include "AnimGenOfflineRetargeting.h"
#include "AnimGenOfflineTargetPoseData.h"
#include "Containers/Array.h"
#include "Engine/SkeletalMesh.h"
#include "KimodoPoseGenerator.h"
#include "Math/Transform.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "Tests/AnimGenOfflineTestFixtures.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// 1. Build a SOMA to UEFN, Manny, or UE4 automatic retarget pair with Kimodo's chain patches.
// 2. Generate three poses with global shoulder rotations of zero, 15, and 30 degrees and retarget all samples.
// 3. Compare each left and right shoulder to arm slope with the source, allowing at most two degrees of error.
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FKimodoShoulderRetargetPoseTest,
	"Animation.AnimGenOffline.Kimodo.Retarget.ShoulderMotion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FKimodoShoulderRetargetPoseTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	Names = {TEXT("UEFN"), TEXT("Manny"), TEXT("UE4")};
	Commands = Names;
}

bool FKimodoShoulderRetargetPoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimGenOffline;
	const UKimodoPoseGenerator* Generator = GetDefault<UKimodoPoseGenerator>();
	TStrongObjectPtr<USkeletalMesh> SourceMesh(Cast<USkeletalMesh>(Generator->GetGenerationSkeletalMeshPath().TryLoad()));
	const TCHAR* TargetPath = Parameters == TEXT("UEFN") ? Tests::TestAssetPaths::UEFNMannequinMesh
		: Parameters == TEXT("UE4") ? Tests::TestAssetPaths::UE4MannequinMesh : Tests::TestAssetPaths::MannyMesh;
	TStrongObjectPtr<USkeletalMesh> TargetMesh(LoadObject<USkeletalMesh>(nullptr, TargetPath));
	if (!TestNotNull(TEXT("SOMA mesh"), SourceMesh.Get()) || !TestNotNull(TEXT("Target mesh"), TargetMesh.Get()) || !SourceMesh || !TargetMesh)
	{
		return false;
	}

	FAnimGenOfflineRetargetCache* Cache = FAnimGenOfflineModule::GetRetargetCache();
	if (!TestNotNull(TEXT("Retarget cache"), Cache) || !Cache)
	{
		return false;
	}
	const FAnimGenOfflineRetargetPair* Pair = Cache->GetOrBuild(
		SourceMesh.Get(), TargetMesh.Get(), Generator->GetRetargetChainPatches());
	if (!TestTrue(TEXT("SOMA retarget pair builds"), Pair && Pair->bIsValid) || !Pair || !Pair->ForwardRetargeter)
	{
		return false;
	}

	const FReferenceSkeleton& Skeleton = SourceMesh->GetRefSkeleton();
	const int32 LeftShoulderIndex = Skeleton.FindBoneIndex(FName("LeftShoulder"));
	const int32 RightShoulderIndex = Skeleton.FindBoneIndex(FName("RightShoulder"));
	if (!TestTrue(TEXT("SOMA shoulders exist"), LeftShoulderIndex != INDEX_NONE && RightShoulderIndex != INDEX_NONE))
	{
		return false;
	}

	FAnimGenOfflineTargetPoseData Input;
	Input.BoneNames.Reserve(Skeleton.GetNum());
	for (int32 BoneIndex = 0; BoneIndex < Skeleton.GetNum(); ++BoneIndex)
	{
		Input.BoneNames.Add(Skeleton.GetBoneName(BoneIndex));
	}
	const double ShoulderAngles[] = {0.0, 15.0, 30.0};
	Input.PoseKeyframes.SetNum(UE_ARRAY_COUNT(ShoulderAngles));
	TArray<FTransform> GlobalPose;
	GlobalPose.SetNum(Skeleton.GetNum());
	for (int32 FrameIndex = 0; FrameIndex < Input.PoseKeyframes.Num(); ++FrameIndex)
	{
		FAnimGenOfflineTargetPoseKeyframe& Key = Input.PoseKeyframes[FrameIndex];
		Key.FrameIndex = FrameIndex;
		Key.KeyTick = FFrameNumber(FrameIndex * 800);
		Key.BonePositions.Reserve(Skeleton.GetNum());
		Key.BoneRotations.Reserve(Skeleton.GetNum());
		for (int32 BoneIndex = 0; BoneIndex < Skeleton.GetNum(); ++BoneIndex)
		{
			const int32 ParentIndex = Skeleton.GetParentIndex(BoneIndex);
			const FTransform ParentTransform = ParentIndex == INDEX_NONE ? FTransform::Identity : GlobalPose[ParentIndex];
			GlobalPose[BoneIndex] = Skeleton.GetRefBonePose()[BoneIndex] * ParentTransform;
			if (BoneIndex == LeftShoulderIndex || BoneIndex == RightShoulderIndex)
			{
				const FName ArmName = BoneIndex == LeftShoulderIndex ? FName("LeftArm") : FName("RightArm");
				const int32 ArmIndex = Skeleton.FindBoneIndex(ArmName);
				const FVector ArmDirection = GlobalPose[BoneIndex].TransformVectorNoScale(Skeleton.GetRefBonePose()[ArmIndex].GetLocation()).GetSafeNormal();
				const FVector RotationAxis = FVector::CrossProduct(ArmDirection, FVector::DownVector).GetSafeNormal();
				const FQuat Motion(RotationAxis, FMath::DegreesToRadians(ShoulderAngles[FrameIndex]));
				GlobalPose[BoneIndex].SetRotation(Motion * GlobalPose[BoneIndex].GetRotation());
			}
			Key.BonePositions.Add(FVector3f(GlobalPose[BoneIndex].GetLocation()));
			Key.BoneRotations.Add(FQuat4f(GlobalPose[BoneIndex].GetRotation()));
		}
	}

	FAnimGenOfflineTargetPoseData Output;
	if (!TestTrue(TEXT("SOMA shoulder poses retarget"), RetargetTargetPoseData(*Pair->ForwardRetargeter, Input, Output)) ||
		!TestEqual(TEXT("All motion samples retained"), Output.PoseKeyframes.Num(), Input.PoseKeyframes.Num()))
	{
		return false;
	}

	struct FShoulderBones
	{
		FName SourceShoulder;
		FName SourceArm;
		FName TargetShoulder;
		FName TargetArm;
	};
	const FShoulderBones Shoulders[] = {
		{FName("LeftShoulder"), FName("LeftArm"), FName("clavicle_l"), FName("upperarm_l")},
		{FName("RightShoulder"), FName("RightArm"), FName("clavicle_r"), FName("upperarm_r")}
	};
	for (const FShoulderBones& Shoulder : Shoulders)
	{
		const int32 SourceShoulderIndex = Input.BoneNames.IndexOfByKey(Shoulder.SourceShoulder);
		const int32 SourceArmIndex = Input.BoneNames.IndexOfByKey(Shoulder.SourceArm);
		const int32 TargetShoulderIndex = Output.BoneNames.IndexOfByKey(Shoulder.TargetShoulder);
		const int32 TargetArmIndex = Output.BoneNames.IndexOfByKey(Shoulder.TargetArm);
		if (!TestTrue(TEXT("Shoulder output bones exist"), SourceArmIndex != INDEX_NONE &&
			TargetShoulderIndex != INDEX_NONE && TargetArmIndex != INDEX_NONE))
		{
			return false;
		}
		for (int32 FrameIndex = 0; FrameIndex < Input.PoseKeyframes.Num(); ++FrameIndex)
		{
			const FAnimGenOfflineTargetPoseKeyframe& SourceKey = Input.PoseKeyframes[FrameIndex];
			const FAnimGenOfflineTargetPoseKeyframe& TargetKey = Output.PoseKeyframes[FrameIndex];
			const FVector SourceDirection = FVector(SourceKey.BonePositions[SourceArmIndex] - SourceKey.BonePositions[SourceShoulderIndex]).GetSafeNormal();
			const FVector TargetDirection = FVector(TargetKey.BonePositions[TargetArmIndex] - TargetKey.BonePositions[TargetShoulderIndex]).GetSafeNormal();
			const double SourceSlope = FMath::RadiansToDegrees(FMath::Asin(SourceDirection.Z));
			const double TargetSlope = FMath::RadiansToDegrees(FMath::Asin(TargetDirection.Z));
			TestTrue(*FString::Printf(TEXT("%s sample %d preserves shoulder slope (source %.3f, target %.3f)"),
				*Shoulder.TargetShoulder.ToString(), FrameIndex, SourceSlope, TargetSlope), FMath::Abs(SourceSlope - TargetSlope) < 2.0);
		}
	}
	return true;
}

#endif

