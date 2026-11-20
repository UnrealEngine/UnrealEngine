// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataInterfaces/OptimusDataInterfaceAdvancedSkeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "UObject/Package.h"

namespace UE::Optimus::LayeredSkinningTests
{
	/** A chain of three bones: root, then two children, one under the other. */
	static FReferenceSkeleton MakeRefSkeleton()
	{
		FReferenceSkeleton RefSkeleton;
		{
			FReferenceSkeletonModifier Modifier(RefSkeleton, nullptr);
			Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
			Modifier.Add(FMeshBoneInfo(TEXT("Upper"), TEXT("Upper"), 0), FTransform(FVector(0.0, 0.0, 10.0)));
			Modifier.Add(FMeshBoneInfo(TEXT("Lower"), TEXT("Lower"), 1), FTransform(FQuat(FVector::ZAxisVector, UE_HALF_PI), FVector(0.0, 0.0, 20.0)));
		}

		return RefSkeleton;
	}

	/** A component space pose where each bone also rotates away from its reference transform. */
	static TArray<FTransform> MakePose(const FReferenceSkeleton& RefSkeleton)
	{
		const TArray<FTransform>& RefPose = RefSkeleton.GetRefBonePose();
		TArray<FTransform> Pose;
		Pose.Add(FTransform(FVector(5.0, 0.0, 0.0)));
		Pose.Add(FTransform(FQuat(FVector::XAxisVector, UE_PI / 6.0)) * RefPose[1] * Pose[0]);
		Pose.Add(FTransform(FQuat(FVector::YAxisVector, UE_PI / 4.0)) * RefPose[2] * Pose[1]);
		return Pose;
	}

	/** LOD render data with one section and one vertex per given bone, fully weighted to that bone. */
	static TRefCountPtr<FSkeletalMeshLODRenderData> MakeLODWeightedToBones(TConstArrayView<int32> BoneIndices)
	{
		TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeRefCount<FSkeletalMeshLODRenderData>();

		const int32 NumVertices = BoneIndices.Num();
		FSkelMeshRenderSection& Section = LODData->RenderSections.AddDefaulted_GetRef();
		Section.BaseVertexIndex = 0;
		Section.NumVertices = NumVertices;

		TArray<FSkinWeightInfo> Weights;
		Weights.Reserve(NumVertices);
		for (const int32 BoneIndex : BoneIndices)
		{
			FSkinWeightInfo& Weight = Weights.AddZeroed_GetRef();
			Weight.InfluenceBones[0] = static_cast<FBoneIndexType>(Section.BoneMap.Num());
			Weight.InfluenceWeights[0] = MAX_uint16;
			Section.BoneMap.Add(static_cast<FBoneIndexType>(BoneIndex));
		}

		FSkinWeightVertexBuffer& WeightBuffer = LODData->SkinWeightVertexBuffer;
		WeightBuffer.SetNeedsCPUAccess(true);
		WeightBuffer.SetMaxBoneInfluences(1);
		WeightBuffer = Weights;
		return LODData;
	}

	/** The bone matrix layered skinning computes for a weighted bone, rooted at the parent of its boundary bone. */
	static FTransform MakeLayeredBoneMatrix(const FTransform& LayerSpaceInitialTransform, const FTransform& BoundaryParentTransform, const FTransform& BoneTransform)
	{
		return (LayerSpaceInitialTransform * BoundaryParentTransform).Inverse() * BoneTransform;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusLayeredSkinningPerLODTest, "System.Plugins.DeformerGraph.AdvancedSkeleton.LayeredSkinningUsesEachLODsBoundaries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FOptimusLayeredSkinningPerLODTest::RunTest(const FString& Parameters)
{
	using namespace UE::Optimus::LayeredSkinningTests;

	const FReferenceSkeleton RefSkeleton = MakeRefSkeleton();
	const TArray<FTransform>& RefPose = RefSkeleton.GetRefBonePose();
	const TArray<FTransform> Pose = MakePose(RefSkeleton);

	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetComponentSpaceTransformsDoubleBuffering(false);
	Component->GetEditableComponentSpaceTransforms() = Pose;

	UOptimusAdvancedSkeletonDataProvider* Provider = NewObject<UOptimusAdvancedSkeletonDataProvider>(GetTransientPackage(), NAME_None, RF_Transient);
	Provider->SkeletalMesh = Component;

	// LOD 0 weights the lower bone, which is then its own boundary. LOD 1 weights only the upper bone, which makes the upper bone the boundary of the whole chain.
	const int32 DetailedLOD = 0;
	const int32 ReducedLOD = 1;
	const TRefCountPtr<FSkeletalMeshLODRenderData> DetailedLODData = MakeLODWeightedToBones({ 2 });
	const TRefCountPtr<FSkeletalMeshLODRenderData> ReducedLODData = MakeLODWeightedToBones({ 1 });

	TArray<FTransform> ReducedMatrices;
	const bool bReducedComputed = Provider->ComputeBoneTransformsForLayeredSkinning(ReducedMatrices, ReducedLOD, *ReducedLODData, RefSkeleton);
	if (!TestTrue(TEXT("The reduced LOD computes its bone matrices"), bReducedComputed) || !TestEqual(TEXT("The reduced LOD has a matrix per bone"), ReducedMatrices.Num(), RefSkeleton.GetNum()))
	{
		return false;
	}

	const FTransform ExpectedUpper = MakeLayeredBoneMatrix(RefPose[1], Pose[0], Pose[1]);
	TestTrue(TEXT("The reduced LOD roots the upper bone at the root"), ReducedMatrices[1].Equals(ExpectedUpper, UE_KINDA_SMALL_NUMBER));

	// The detailed LOD must build its own boundaries instead of reusing the ones of the LOD computed first.
	TArray<FTransform> DetailedMatrices;
	const bool bDetailedComputed = Provider->ComputeBoneTransformsForLayeredSkinning(DetailedMatrices, DetailedLOD, *DetailedLODData, RefSkeleton);
	if (!TestTrue(TEXT("The detailed LOD computes its bone matrices"), bDetailedComputed) || !TestEqual(TEXT("The detailed LOD has a matrix per bone"), DetailedMatrices.Num(), RefSkeleton.GetNum()))
	{
		return false;
	}

	const FTransform ExpectedLower = MakeLayeredBoneMatrix(RefPose[2], Pose[1], Pose[2]);
	const FTransform LowerWithReducedBoundary = MakeLayeredBoneMatrix(RefPose[2] * RefPose[1], Pose[0], Pose[2]);
	TestFalse(TEXT("The two boundaries give the lower bone different matrices"), ExpectedLower.Equals(LowerWithReducedBoundary, UE_KINDA_SMALL_NUMBER));
	TestTrue(TEXT("The detailed LOD roots the lower bone at the upper bone"), DetailedMatrices[2].Equals(ExpectedLower, UE_KINDA_SMALL_NUMBER));

	// The render thread may still skin with the reduced LOD, so its weighted bones keep their matrices.
	TestTrue(TEXT("The detailed LOD keeps the upper bone matrix of the reduced LOD"), DetailedMatrices[1].Equals(ExpectedUpper, UE_KINDA_SMALL_NUMBER));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusLayeredSkinningWithoutPoseTest, "System.Plugins.DeformerGraph.AdvancedSkeleton.LayeredSkinningSkipsComponentWithoutPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FOptimusLayeredSkinningWithoutPoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::Optimus::LayeredSkinningTests;

	const FReferenceSkeleton RefSkeleton = MakeRefSkeleton();

	// A leader pose follower allocates no component space transforms of its own.
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetComponentSpaceTransformsDoubleBuffering(false);
	Component->GetEditableComponentSpaceTransforms().Reset();

	UOptimusAdvancedSkeletonDataProvider* Provider = NewObject<UOptimusAdvancedSkeletonDataProvider>(GetTransientPackage(), NAME_None, RF_Transient);
	Provider->SkeletalMesh = Component;

	const int32 LODIndex = 0;
	const TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeLODWeightedToBones({ 2 });
	TArray<FTransform> Matrices;
	const bool bComputed = Provider->ComputeBoneTransformsForLayeredSkinning(Matrices, LODIndex, *LODData, RefSkeleton);
	TestFalse(TEXT("Layered skinning is skipped without a pose that matches the skeleton"), bComputed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusLayeredSkinningWithoutCPUWeightsTest, "System.Plugins.DeformerGraph.AdvancedSkeleton.LayeredSkinningSkipsLODWithoutCPUWeights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FOptimusLayeredSkinningWithoutCPUWeightsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Optimus::LayeredSkinningTests;

	const FReferenceSkeleton RefSkeleton = MakeRefSkeleton();

	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetComponentSpaceTransformsDoubleBuffering(false);
	Component->GetEditableComponentSpaceTransforms() = MakePose(RefSkeleton);

	UOptimusAdvancedSkeletonDataProvider* Provider = NewObject<UOptimusAdvancedSkeletonDataProvider>(GetTransientPackage(), NAME_None, RF_Transient);
	Provider->SkeletalMesh = Component;

	// Cooked skin weights keep no CPU copy once uploaded.
	const int32 LODIndex = 0;
	const TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeLODWeightedToBones({ 2 });
	LODData->SkinWeightVertexBuffer.SetNeedsCPUAccess(false);

	TArray<FTransform> Matrices;
	const bool bComputed = Provider->ComputeBoneTransformsForLayeredSkinning(Matrices, LODIndex, *LODData, RefSkeleton);
	TestFalse(TEXT("Layered skinning is skipped for skin weights without CPU data"), bComputed);
	TestFalse(TEXT("No boundaries are cached from skin weights without CPU data"), Provider->LayeredSkinLODCaches.IsValidIndex(LODIndex) && Provider->LayeredSkinLODCaches[LODIndex].IsSet());
	return true;
}

namespace UE::Optimus::LayeredSkinningTests
{
	/** A follower without a pose of its own, driven by a leader that stores the upper and lower bones in swapped order. */
	struct FLeaderPoseSetup
	{
		USkeletalMeshComponent* Leader = nullptr;
		USkeletalMeshComponent* Follower = nullptr;
		UOptimusAdvancedSkeletonDataProvider* Provider = nullptr;

		explicit FLeaderPoseSetup(const TArray<FTransform>& FollowerOrderPose)
		{
			Leader = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Leader->SetComponentSpaceTransformsDoubleBuffering(false);
			Leader->GetEditableComponentSpaceTransforms() = { FollowerOrderPose[0], FollowerOrderPose[2], FollowerOrderPose[1] };
			Leader->GetEditableBoneVisibilityStates().Init(BVS_Visible, FollowerOrderPose.Num());

			Follower = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Follower->SetComponentSpaceTransformsDoubleBuffering(false);
			Follower->GetEditableComponentSpaceTransforms().Reset();
			Follower->LeaderPoseComponent = Leader;
			Follower->GetMutableLeaderBoneMap() = { 0, 2, 1 };

			Provider = NewObject<UOptimusAdvancedSkeletonDataProvider>(GetTransientPackage(), NAME_None, RF_Transient);
			Provider->SkeletalMesh = Follower;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusLayeredSkinningLeaderPoseTest, "System.Plugins.DeformerGraph.AdvancedSkeleton.LayeredSkinningMapsLeaderPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FOptimusLayeredSkinningLeaderPoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::Optimus::LayeredSkinningTests;

	const FReferenceSkeleton RefSkeleton = MakeRefSkeleton();
	const TArray<FTransform>& RefPose = RefSkeleton.GetRefBonePose();
	const TArray<FTransform> Pose = MakePose(RefSkeleton);
	const int32 LODIndex = 0;
	const TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeLODWeightedToBones({ 2 });

	// Mapped bones take the leader's transforms through the leader bone map.
	{
		FLeaderPoseSetup Setup(Pose);
		TArray<FTransform> Matrices;
		const bool bComputed = Setup.Provider->ComputeBoneTransformsForLayeredSkinning(Matrices, LODIndex, *LODData, RefSkeleton);
		if (!TestTrue(TEXT("A follower computes its bone matrices from the leader's pose"), bComputed) || !TestEqual(TEXT("The follower has a matrix per bone"), Matrices.Num(), RefSkeleton.GetNum()))
		{
			return false;
		}

		const FTransform Expected = MakeLayeredBoneMatrix(RefPose[2], Pose[1], Pose[2]);
		const FTransform ExpectedInLeaderOrder = MakeLayeredBoneMatrix(RefPose[2], Pose[2], Pose[1]);
		TestFalse(TEXT("The leader's bone order gives the lower bone a different matrix"), Expected.Equals(ExpectedInLeaderOrder, UE_KINDA_SMALL_NUMBER));
		TestTrue(TEXT("The lower bone uses the leader's mapped transforms"), Matrices[2].Equals(Expected, UE_KINDA_SMALL_NUMBER));
	}

	// A bone missing from the leader composes its ref pose onto its parent.
	{
		FLeaderPoseSetup Setup(Pose);
		Setup.Follower->GetMutableLeaderBoneMap()[2] = INDEX_NONE;

		const TRefCountPtr<FSkeletalMeshLODRenderData> UpperBoundaryLODData = MakeLODWeightedToBones({ 1, 2 });
		TArray<FTransform> Matrices;
		const bool bComputed = Setup.Provider->ComputeBoneTransformsForLayeredSkinning(Matrices, LODIndex, *UpperBoundaryLODData, RefSkeleton);
		if (!TestTrue(TEXT("A follower with an unmapped bone computes its bone matrices"), bComputed) || !TestEqual(TEXT("The follower has a matrix per bone"), Matrices.Num(), RefSkeleton.GetNum()))
		{
			return false;
		}

		const FTransform Expected = MakeLayeredBoneMatrix(RefPose[2] * RefPose[1], Pose[0], RefPose[2] * Pose[1]);
		TestFalse(TEXT("The posed upper bone moves the unmapped lower bone away from identity"), Expected.Equals(FTransform::Identity, UE_KINDA_SMALL_NUMBER));
		TestTrue(TEXT("The unmapped lower bone follows the upper bone in its ref pose"), Matrices[2].Equals(Expected, UE_KINDA_SMALL_NUMBER));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusLayeredSkinningLeaderHiddenBoneTest, "System.Plugins.DeformerGraph.AdvancedSkeleton.LayeredSkinningCollapsesBonesHiddenOnLeader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FOptimusLayeredSkinningLeaderHiddenBoneTest::RunTest(const FString& Parameters)
{
	using namespace UE::Optimus::LayeredSkinningTests;

	const FReferenceSkeleton RefSkeleton = MakeRefSkeleton();
	const TArray<FTransform>& RefPose = RefSkeleton.GetRefBonePose();
	const TArray<FTransform> Pose = MakePose(RefSkeleton);

#if !UE_BUILD_SHIPPING
	TGuardValue<bool> ForceShowHiddenBones(GSkinnedMeshForceShowHiddenBones, false);
#endif

	FLeaderPoseSetup Setup(Pose);
	const int32 LeaderUpperBoneIndex = 2;
	Setup.Leader->GetEditableBoneVisibilityStates()[LeaderUpperBoneIndex] = BVS_ExplicitlyHidden;

	const int32 LODIndex = 0;
	const TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeLODWeightedToBones({ 1 });
	TArray<FTransform> Matrices;
	const bool bComputed = Setup.Provider->ComputeBoneTransformsForLayeredSkinning(Matrices, LODIndex, *LODData, RefSkeleton);
	if (!TestTrue(TEXT("A follower computes its bone matrices"), bComputed) || !TestEqual(TEXT("The follower has a matrix per bone"), Matrices.Num(), RefSkeleton.GetNum()))
	{
		return false;
	}

	FTransform HiddenUpper = Pose[0];
	HiddenUpper.SetScale3D(FVector::ZeroVector);
	const FTransform Expected = MakeLayeredBoneMatrix(RefPose[1], Pose[0], HiddenUpper);
	const FTransform ExpectedVisible = MakeLayeredBoneMatrix(RefPose[1], Pose[0], Pose[1]);
	TestFalse(TEXT("Hiding the upper bone changes its matrix"), Expected.Equals(ExpectedVisible, UE_KINDA_SMALL_NUMBER));
	TestTrue(TEXT("The upper bone hidden on the leader collapses onto the root"), Matrices[1].Equals(Expected, UE_KINDA_SMALL_NUMBER));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
