// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimPose.h"
#include "Animation/Skeleton.h"
#include "BoneContainer.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Anim::AnimPoseTests
{
	/** Exposes the protected FAnimPose initialization to the test */
	struct FAnimPoseTestAccess : public FAnimPose
	{
		using FAnimPose::Init;
		using FAnimPose::SetToRefPose;
	};
}

// The required bones of a LOD can leave out bones of the mesh. The bone container then maps compact pose indices to
// mesh pose indices that differ from them. Initializing an anim pose from that container must use the compact pose
// indices, instead of reading the compact pose arrays at mesh pose indices past their end (UE-404227).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimPoseInitPartialBoneContainerTest, "System.Engine.Animation.AnimPose.InitFromPartialBoneContainer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimPoseInitPartialBoneContainerTest::RunTest(const FString& Parameters)
{
	const FName RootBoneName(TEXT("Root"));
	const FName StrippedBoneName(TEXT("StrippedBone"));
	const FName PresentBoneName(TEXT("PresentBone"));
	const FName ChildBoneName(TEXT("ChildBone"));
	const FVector PresentBoneRefTranslation(0.0, 20.0, 0.0);
	const FVector ChildBoneRefTranslation(0.0, 0.0, 30.0);

	TStrongObjectPtr<USkeleton> Skeleton(NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient));
	{
		// The modifier rebuilds the reference skeleton in its destructor, so close its scope before the skeleton is used
		FReferenceSkeletonModifier SkeletonModifier(Skeleton.Get());
		SkeletonModifier.Add(FMeshBoneInfo(RootBoneName, RootBoneName.ToString(), INDEX_NONE), FTransform::Identity);
		SkeletonModifier.Add(FMeshBoneInfo(StrippedBoneName, StrippedBoneName.ToString(), 0), FTransform(FVector(10.0, 0.0, 0.0)));
		SkeletonModifier.Add(FMeshBoneInfo(PresentBoneName, PresentBoneName.ToString(), 0), FTransform(PresentBoneRefTranslation));
		SkeletonModifier.Add(FMeshBoneInfo(ChildBoneName, ChildBoneName.ToString(), 2), FTransform(ChildBoneRefTranslation));
	}

	// The required bones exclude the stripped bone (mesh index 1): compact indices 0, 1, 2 map to mesh indices 0, 2, 3
	const TArray<FBoneIndexType> RequiredBoneIndices = { 0, 2, 3 };
	const FBoneContainer BoneContainer(RequiredBoneIndices, UE::Anim::FCurveFilterSettings(), *Skeleton.Get());
	if (!TestTrue(TEXT("Bone container is valid"), BoneContainer.IsValid()))
	{
		return false;
	}

	// Confirm the setup that triggers the crash: the mesh pose indices go past the end of the compact pose
	TestEqual(TEXT("Compact pose bone count"), BoneContainer.GetCompactPoseNumBones(), 3);

	UE::Anim::AnimPoseTests::FAnimPoseTestAccess Pose;
	Pose.Init(BoneContainer);
	// The pose script functions only accept a populated pose
	Pose.SetToRefPose();

	TArray<FName> BoneNames;
	UAnimPoseExtensions::GetBoneNames(Pose, BoneNames);
	TestTrue(TEXT("Bone names"), BoneNames == TArray<FName>({ RootBoneName, PresentBoneName, ChildBoneName }));

	TestTrue(TEXT("Present bone local ref pose"), UAnimPoseExtensions::GetRefBonePose(Pose, PresentBoneName, EAnimPoseSpaces::Local).GetTranslation().Equals(PresentBoneRefTranslation));
	TestTrue(TEXT("Child bone world ref pose"), UAnimPoseExtensions::GetRefBonePose(Pose, ChildBoneName, EAnimPoseSpaces::World).GetTranslation().Equals(PresentBoneRefTranslation + ChildBoneRefTranslation));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
