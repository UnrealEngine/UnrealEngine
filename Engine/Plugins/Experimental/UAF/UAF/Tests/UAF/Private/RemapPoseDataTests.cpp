// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "GenerationTools.h"
#include "ReferencePose.h"
#include "ReferencePoseTestUtils.h"
#include "RemapPoseData.h"
#include "UObject/Package.h"

#include <catch2/catch_test_macros.hpp>

// FRemapPoseData::ShouldReinit compared the mesh of each input pose with the mesh of the pose pointer that Reinit stored.
// FRemapPoseDataPool keys on the pose addresses, so the stored pointer was the input pose and a mesh change was never found.

TEST_CASE("UAF.RemapPoseData.ReinitWhenMeshChanges", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::ReferencePoseTests;

	const FName RootBoneName(TEXT("Root"));
	const FName ChildBoneName(TEXT("Child"));

	// Creates a mesh with a skeleton that has all of its bones
	auto CreateSkeletalMeshWithSkeleton = [](TConstArrayView<FName> BoneNames)
		{
			USkeletalMesh* SkeletalMesh = CreateSkeletalMesh(BoneNames);
			USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage());
			REQUIRE(Skeleton->MergeAllBonesToBoneTree(SkeletalMesh));
			SkeletalMesh->SetSkeleton(Skeleton);
			return SkeletalMesh;
		};

	UE::UAF::FReferencePose SourceReferencePose;
	REQUIRE(FGenerationTools::GenerateReferencePose(nullptr, CreateSkeletalMeshWithSkeleton({ RootBoneName, ChildBoneName }), SourceReferencePose));

	UE::UAF::FReferencePose TargetReferencePose;
	REQUIRE(FGenerationTools::GenerateReferencePose(nullptr, CreateSkeletalMeshWithSkeleton({ RootBoneName, ChildBoneName }), TargetReferencePose));

	FRemapPoseData RemapData;
	CHECK(RemapData.ShouldReinit(SourceReferencePose, TargetReferencePose));

	RemapData.Reinit(SourceReferencePose, TargetReferencePose);
	CHECK_FALSE(RemapData.ShouldReinit(SourceReferencePose, TargetReferencePose));

	// Generate the source pose again for another mesh. The pose keeps its address.
	SourceReferencePose = UE::UAF::FReferencePose();
	REQUIRE(FGenerationTools::GenerateReferencePose(nullptr, CreateSkeletalMeshWithSkeleton({ RootBoneName }), SourceReferencePose));
	CHECK(RemapData.ShouldReinit(SourceReferencePose, TargetReferencePose));

	// The same for the target pose
	RemapData.Reinit(SourceReferencePose, TargetReferencePose);
	CHECK_FALSE(RemapData.ShouldReinit(SourceReferencePose, TargetReferencePose));

	TargetReferencePose = UE::UAF::FReferencePose();
	REQUIRE(FGenerationTools::GenerateReferencePose(nullptr, CreateSkeletalMeshWithSkeleton({ RootBoneName }), TargetReferencePose));
	CHECK(RemapData.ShouldReinit(SourceReferencePose, TargetReferencePose));
}
