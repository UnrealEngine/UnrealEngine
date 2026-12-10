// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SkeletalMeshTypes.h"
#include "SkeletalRenderPublic.h"
#include "Tests/AutomationCommon.h"

namespace UE::SkinnedMesh::ComponentCPUSkinningTests
{
namespace
{
	constexpr float PositionTolerance = 1.e-2f;
	constexpr int32 MaxReportedMismatches = 8;

	const TCHAR* const TestMeshPaths[] =
	{
		TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"),
		TEXT("/Engine/EditorMeshes/SkeletalMesh/DefaultSkeletalMesh.DefaultSkeletalMesh"),
	};

	UPoseableMeshComponent* AddPoseableComponent(UWorld& World, USkeletalMesh& SkeletalMesh)
	{
		UPoseableMeshComponent* Component = NewObject<UPoseableMeshComponent>(&World, NAME_None, RF_Transient);
		Component->SetSkinnedAssetAndUpdate(&SkeletalMesh);
		Component->RegisterComponentWithWorld(&World);
		return Component;
	}

	/** Moves every bone, the root included, so that skinned vertices move off the reference pose. */
	void PoseAllBones(UPoseableMeshComponent& Component)
	{
		const FReferenceSkeleton& RefSkeleton = Component.GetSkinnedAsset()->GetRefSkeleton();
		for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
		{
			const FName BoneName = RefSkeleton.GetBoneName(BoneIndex);
			const double BoneOrdinal = BoneIndex + 1;
			FTransform BoneTransform = Component.GetBoneTransformByName(BoneName, EBoneSpaces::ComponentSpace);
			BoneTransform.ConcatenateRotation(FQuat(FVector(1.0, 0.5, 0.25).GetSafeNormal(), FMath::DegreesToRadians(10.0 * BoneOrdinal)));
			BoneTransform.AddToTranslation(FVector(1.0, -2.0, 3.0) * BoneOrdinal);
			Component.SetBoneTransformByName(BoneName, BoneTransform, EBoneSpaces::ComponentSpace);
		}

		Component.RefreshBoneTransforms();
	}

	/**
	 * For each vertex of the LOD, the skeleton bone after its first influence in its section's bone map,
	 * so that a rigid override differs from the mesh weights wherever the section has more than one bone.
	 */
	TArray<int32> GetReassignedBones(const FSkeletalMeshLODRenderData& LODData, int32& OutNumReassigned)
	{
		OutNumReassigned = 0;
		TArray<int32> Bones;
		Bones.SetNumZeroed(LODData.GetNumVertices());
		for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
		{
			for (uint32 SectionVertexIndex = 0; SectionVertexIndex < Section.NumVertices; ++SectionVertexIndex)
			{
				const uint32 VertexIndex = Section.BaseVertexIndex + SectionVertexIndex;
				const int32 SectionBoneIndex = LODData.SkinWeightVertexBuffer.GetBoneIndex(VertexIndex, 0);
				const int32 ReassignedSectionBoneIndex = (SectionBoneIndex + 1) % Section.BoneMap.Num();
				Bones[VertexIndex] = Section.BoneMap[ReassignedSectionBoneIndex];
				OutNumReassigned += ReassignedSectionBoneIndex == SectionBoneIndex ? 0 : 1;
			}
		}

		return Bones;
	}

	TArray<FSkelMeshSkinWeightInfo> MakeRigidSkinWeights(TConstArrayView<int32> VertexBones)
	{
		TArray<FSkelMeshSkinWeightInfo> Weights;
		Weights.SetNumZeroed(VertexBones.Num());
		for (int32 VertexIndex = 0; VertexIndex < VertexBones.Num(); ++VertexIndex)
		{
			Weights[VertexIndex].Bones[0] = VertexBones[VertexIndex];
			Weights[VertexIndex].Weights[0] = 255;
		}

		return Weights;
	}

	TArray<FVector3f> GetBindPositions(const FSkeletalMeshLODRenderData& LODData)
	{
		TArray<FVector3f> Positions;
		Positions.SetNumUninitialized(LODData.GetNumVertices());
		for (int32 VertexIndex = 0; VertexIndex < Positions.Num(); ++VertexIndex)
		{
			Positions[VertexIndex] = LODData.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(VertexIndex);
		}

		return Positions;
	}

	/** Rigid skinning of the bind positions with the component's pose: inverse reference pose, then the bone's component space transform. */
	TArray<FVector3f> SkinRigidly(const USkinnedMeshComponent& Component, TConstArrayView<FVector3f> BindPositions, TConstArrayView<int32> VertexBones)
	{
		const TArray<FMatrix44f>& RefBasesInvMatrix = CastChecked<USkeletalMesh>(Component.GetSkinnedAsset())->GetRefBasesInvMatrix();
		TConstArrayView<FTransform> ComponentSpaceTransforms = Component.GetComponentSpaceTransforms();

		TArray<FVector3f> Positions;
		Positions.SetNumUninitialized(BindPositions.Num());
		for (int32 VertexIndex = 0; VertexIndex < BindPositions.Num(); ++VertexIndex)
		{
			const int32 BoneIndex = VertexBones[VertexIndex];
			const FMatrix44f BoneMatrix = RefBasesInvMatrix[BoneIndex] * FMatrix44f(ComponentSpaceTransforms[BoneIndex].ToMatrixWithScale());
			Positions[VertexIndex] = BoneMatrix.TransformPosition(BindPositions[VertexIndex]);
		}

		return Positions;
	}

	void TestPositionsMatch(FAutomationTestBase& Test, const FString& CaseName, TConstArrayView<FFinalSkinVertex> Actual, TConstArrayView<FVector3f> Expected)
	{
		if (!Test.TestEqual(*FString::Printf(TEXT("%s: vertex count"), *CaseName), Actual.Num(), Expected.Num()))
		{
			return;
		}

		int32 NumMismatches = 0;
		float MaxError = 0.0f;
		for (int32 VertexIndex = 0; VertexIndex < Actual.Num(); ++VertexIndex)
		{
			const float Error = FVector3f::Distance(Actual[VertexIndex].Position, Expected[VertexIndex]);
			MaxError = FMath::Max(MaxError, Error);
			const bool bMatches = Error <= PositionTolerance;
			if (!bMatches && NumMismatches++ < MaxReportedMismatches)
			{
				Test.AddError(FString::Printf(TEXT("%s: vertex %d is at %s, expected %s"), *CaseName, VertexIndex, *Actual[VertexIndex].Position.ToString(), *Expected[VertexIndex].ToString()));
			}
		}

		Test.AddInfo(FString::Printf(TEXT("%s: %d vertices, %d mismatches, max position error %f"), *CaseName, Actual.Num(), NumMismatches, MaxError));
	}

	float GetMaxDisplacement(TConstArrayView<FFinalSkinVertex> Vertices, TConstArrayView<FVector3f> BindPositions)
	{
		float MaxDisplacement = 0.0f;
		for (int32 VertexIndex = 0; VertexIndex < FMath::Min(Vertices.Num(), BindPositions.Num()); ++VertexIndex)
		{
			MaxDisplacement = FMath::Max(MaxDisplacement, FVector3f::Distance(Vertices[VertexIndex].Position, BindPositions[VertexIndex]));
		}

		return MaxDisplacement;
	}

	template<typename FRunCase>
	bool ForEachTestMesh(FAutomationTestBase& Test, FRunCase&& RunCase)
	{
		if (!FApp::CanEverRender())
		{
			Test.AddInfo(TEXT("Skipped: this process doesn't render, so components have no mesh objects."));
			return true;
		}

		FTestWorldWrapper WorldWrapper;
		if (!WorldWrapper.CreateTestWorld(EWorldType::EditorPreview))
		{
			Test.AddError(TEXT("Failed to create the test world."));
			return false;
		}

		for (const TCHAR* MeshPath : TestMeshPaths)
		{
			USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, MeshPath);
			if (!Test.TestNotNull(*FString::Printf(TEXT("%s loads"), MeshPath), SkeletalMesh) || !Test.TestNotNull(*FString::Printf(TEXT("%s has render data"), MeshPath), SkeletalMesh->GetResourceForRendering()))
			{
				continue;
			}

			RunCase(*WorldWrapper.GetTestWorld(), *SkeletalMesh, FString(MeshPath));
		}

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComponentCPUSkinningReferencePoseTest,
	"System.Engine.SkinnedMesh.CPUSkinning.Component.ReferencePose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FComponentCPUSkinningReferencePoseTest::RunTest(const FString& Parameters)
{
	return ForEachTestMesh(*this, [this](UWorld& World, USkeletalMesh& SkeletalMesh, const FString& MeshPath)
	{
		UPoseableMeshComponent* Component = AddPoseableComponent(World, SkeletalMesh);
		FlushRenderingCommands();

		const FPrimitiveSceneProxy* SceneProxyBefore = Component->SceneProxy;
		const FSkeletalMeshObject* MeshObjectBefore = Component->MeshObject;
		const int32 ForcedLODBefore = Component->GetForcedLOD();

		TArray<FFinalSkinVertex> Vertices;
		Component->GetCPUSkinnedVertices(Vertices, 0);
		FlushRenderingCommands();

		const FSkeletalMeshLODRenderData& LOD0 = SkeletalMesh.GetResourceForRendering()->LODRenderData[0];
		TestPositionsMatch(*this, MeshPath + TEXT(" reference pose"), Vertices, GetBindPositions(LOD0));
		TestTrue(*(MeshPath + TEXT(": the scene proxy is kept")), Component->SceneProxy == SceneProxyBefore);
		TestTrue(*(MeshPath + TEXT(": the mesh object is kept")), Component->MeshObject == MeshObjectBefore);
		TestEqual(*(MeshPath + TEXT(": the forced LOD is restored")), Component->GetForcedLOD(), ForcedLODBefore);

		Component->UnregisterComponent();
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComponentCPUSkinningPosedOverrideTest,
	"System.Engine.SkinnedMesh.CPUSkinning.Component.PosedWithSkinWeightOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FComponentCPUSkinningPosedOverrideTest::RunTest(const FString& Parameters)
{
	return ForEachTestMesh(*this, [this](UWorld& World, USkeletalMesh& SkeletalMesh, const FString& MeshPath)
	{
		const FSkeletalMeshLODRenderData& LOD0 = SkeletalMesh.GetResourceForRendering()->LODRenderData[0];
		int32 NumReassigned = 0;
		const TArray<int32> VertexBones = GetReassignedBones(LOD0, NumReassigned);
		const TArray<FVector3f> BindPositions = GetBindPositions(LOD0);
		AddInfo(FString::Printf(TEXT("%s: the override moves %d of %d vertices to another bone"), *MeshPath, NumReassigned, VertexBones.Num()));

		UPoseableMeshComponent* Component = AddPoseableComponent(World, SkeletalMesh);
		Component->SetSkinWeightOverride(0, MakeRigidSkinWeights(VertexBones));
		PoseAllBones(*Component);
		FlushRenderingCommands();

		TArray<FFinalSkinVertex> Vertices;
		Component->GetCPUSkinnedVertices(Vertices, 0);

		TestPositionsMatch(*this, MeshPath + TEXT(" posed, rigid override"), Vertices, SkinRigidly(*Component, BindPositions, VertexBones));
		TestTrue(*(MeshPath + TEXT(": the pose moves vertices")), GetMaxDisplacement(Vertices, BindPositions) > 1.0f);

		Component->UnregisterComponent();
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComponentCPUSkinningFollowerTest,
	"System.Engine.SkinnedMesh.CPUSkinning.Component.FollowerUsesLeaderPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FComponentCPUSkinningFollowerTest::RunTest(const FString& Parameters)
{
	return ForEachTestMesh(*this, [this](UWorld& World, USkeletalMesh& SkeletalMesh, const FString& MeshPath)
	{
		UPoseableMeshComponent* Leader = AddPoseableComponent(World, SkeletalMesh);
		UPoseableMeshComponent* Follower = AddPoseableComponent(World, SkeletalMesh);
		Follower->SetLeaderPoseComponent(Leader);
		PoseAllBones(*Leader);
		Follower->RefreshBoneTransforms();
		FlushRenderingCommands();

		TArray<FFinalSkinVertex> LeaderVertices;
		Leader->GetCPUSkinnedVertices(LeaderVertices, 0);
		TArray<FFinalSkinVertex> FollowerVertices;
		Follower->GetCPUSkinnedVertices(FollowerVertices, 0);

		TArray<FVector3f> LeaderPositions;
		LeaderPositions.Reserve(LeaderVertices.Num());
		for (const FFinalSkinVertex& Vertex : LeaderVertices)
		{
			LeaderPositions.Add(Vertex.Position);
		}

		const FSkeletalMeshLODRenderData& LOD0 = SkeletalMesh.GetResourceForRendering()->LODRenderData[0];
		TestPositionsMatch(*this, MeshPath + TEXT(" follower vs leader"), FollowerVertices, LeaderPositions);
		TestTrue(*(MeshPath + TEXT(": the leader pose moves the follower's vertices")), GetMaxDisplacement(FollowerVertices, GetBindPositions(LOD0)) > 1.0f);

		Follower->UnregisterComponent();
		Leader->UnregisterComponent();
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComponentCPUSkinningRenderLODTest,
	"System.Engine.SkinnedMesh.CPUSkinning.Component.CachedFinalVerticesAtRenderLOD",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FComponentCPUSkinningRenderLODTest::RunTest(const FString& Parameters)
{
	return ForEachTestMesh(*this, [this](UWorld& World, USkeletalMesh& SkeletalMesh, const FString& MeshPath)
	{
		UPoseableMeshComponent* Component = AddPoseableComponent(World, SkeletalMesh);
		PoseAllBones(*Component);
		FlushRenderingCommands();

		const int32 RenderLODIndex = Component->GetRenderLODIndex();
		TArray<FFinalSkinVertex> CachedVertices;
		Component->GetCPUSkinnedCachedFinalVertices(CachedVertices);
		TArray<FFinalSkinVertex> LODVertices;
		Component->GetCPUSkinnedVertices(LODVertices, RenderLODIndex);

		TArray<FVector3f> LODPositions;
		LODPositions.Reserve(LODVertices.Num());
		for (const FFinalSkinVertex& Vertex : LODVertices)
		{
			LODPositions.Add(Vertex.Position);
		}

		const int32 NumRenderLODVertices = SkeletalMesh.GetResourceForRendering()->LODRenderData[RenderLODIndex].GetNumVertices();
		TestEqual(*(MeshPath + TEXT(": one vertex per render LOD vertex")), CachedVertices.Num(), NumRenderLODVertices);
		TestPositionsMatch(*this, MeshPath + TEXT(" cached final vs explicit render LOD"), CachedVertices, LODPositions);

		Component->UnregisterComponent();
	});
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
