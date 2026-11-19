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

	/** LOD render data with one section whose two vertices are fully weighted to a single bone. */
	static TRefCountPtr<FSkeletalMeshLODRenderData> MakeLODWeightedToBone(int32 BoneIndex)
	{
		TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeRefCount<FSkeletalMeshLODRenderData>();

		const int32 NumVertices = 2;
		FSkelMeshRenderSection& Section = LODData->RenderSections.AddDefaulted_GetRef();
		Section.BaseVertexIndex = 0;
		Section.NumVertices = NumVertices;
		Section.BoneMap.Add(static_cast<FBoneIndexType>(BoneIndex));

		FSkinWeightInfo Weight;
		FMemory::Memzero(&Weight, sizeof(Weight));
		Weight.InfluenceBones[0] = 0;
		Weight.InfluenceWeights[0] = MAX_uint16;

		TArray<FSkinWeightInfo> Weights;
		Weights.Init(Weight, NumVertices);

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
	const TRefCountPtr<FSkeletalMeshLODRenderData> DetailedLODData = MakeLODWeightedToBone(2);
	const TRefCountPtr<FSkeletalMeshLODRenderData> ReducedLODData = MakeLODWeightedToBone(1);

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
	const TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeLODWeightedToBone(2);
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
	const TRefCountPtr<FSkeletalMeshLODRenderData> LODData = MakeLODWeightedToBone(2);
	LODData->SkinWeightVertexBuffer.SetNeedsCPUAccess(false);

	TArray<FTransform> Matrices;
	const bool bComputed = Provider->ComputeBoneTransformsForLayeredSkinning(Matrices, LODIndex, *LODData, RefSkeleton);
	TestFalse(TEXT("Layered skinning is skipped for skin weights without CPU data"), bComputed);
	TestFalse(TEXT("No boundaries are cached from skin weights without CPU data"), Provider->LayeredSkinLODCaches.IsValidIndex(LODIndex) && Provider->LayeredSkinLODCaches[LODIndex].IsSet());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
