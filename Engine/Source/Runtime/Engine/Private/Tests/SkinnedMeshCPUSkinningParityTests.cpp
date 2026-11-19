// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/MorphTarget.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SkeletalRender.h"
#include "SkeletalRenderCPUSkin.h"
#include "SkeletalRenderPublic.h"
#include "SkinnedMeshCPUSkinning.h"
#include "SkinnedMeshSceneProxyDesc.h"
#include "Tests/AutomationCommon.h"

// Compares the legacy CPU-skinned mesh object's cached vertices with the synchronous kernel on the same component and LOD.
// Scaffold for the removal of FSkeletalMeshObjectCPUSkin: delete this file with it.
namespace UE::SkinnedMesh::ParityTests
{
namespace
{
	constexpr float PositionTolerance = 1.e-3f;
	constexpr float MinTangentDot = 0.9995f;

	const TCHAR* const TestMeshPaths[] =
	{
		TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"),
		TEXT("/Engine/EditorMeshes/SkeletalMesh/DefaultSkeletalMesh.DefaultSkeletalMesh"),
	};

	/** The kernel inputs the component skins with once the legacy object is gone: same weight buffer, ref-to-local, morphs and cloth as the legacy object's dynamic data. */
	void SkinWithKernel(const USkinnedMeshComponent& Component, int32 LODIndex, TArray<FFinalSkinVertex>& OutVertices)
	{
		FSkeletalMeshRenderData& RenderData = *Component.GetSkeletalMeshRenderData();
		FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
		const FSkelMeshComponentLODInfo* CompLODInfo = Component.LODInfo.IsValidIndex(LODIndex) ? &Component.LODInfo[LODIndex] : nullptr;

		TArray<FMatrix44f> ReferenceToLocal;
		Component.GetCurrentRefToLocalMatrices(ReferenceToLocal, LODIndex);

		FCPUSkinningInputs Inputs{
			.RenderData = RenderData,
			.LODIndex = LODIndex,
			.Weights = *FSkeletalMeshObject::GetSkinWeightVertexBuffer(LODData, CompLODInfo),
			.ReferenceToLocal = ReferenceToLocal,
			.ActiveMorphTargets = Component.ActiveMorphTargets,
			.MorphTargetWeights = Component.MorphTargetWeights,
		};

		const FSkinnedMeshSceneProxyDynamicData DynamicData(&Component);
		TMap<int32, FClothSimulData> ClothSimulationData;
		if (const IClothSimulationDataProvider* ClothProvider = DynamicData.GetClothSimulationDataProvider())
		{
			FMatrix ClothLocalToWorld = FMatrix::Identity;
			float ClothBlendWeight = 0.0f;
			ClothProvider->GetUpdateClothSimulationData_AnyThread(ClothSimulationData, ClothLocalToWorld, ClothBlendWeight);
			if (IsSkeletalMeshClothBlendEnabled())
			{
				Inputs.Cloth.Emplace(FCPUSkinningCloth{
					.SimulationData = ClothSimulationData,
					.WorldToLocal = ClothLocalToWorld.InverseFast(),
					.WorldScale = Component.GetComponentScale(),
					.BlendWeight = ClothBlendWeight,
				});
			}
		}

		SkinVertices(Inputs, OutVertices);
	}

	/** Switches the component to the legacy CPU object (render state recreate + flush) and copies its cache. INDEX_NONE without one. */
	int32 SkinWithLegacyObject(USkinnedMeshComponent& Component, TArray<FFinalSkinVertex>& OutVertices)
	{
		const bool bEnableCPUSkinning = true;
		const bool bRecreateRenderStateImmediately = true;
		Component.SetCPUSkinningEnabled(bEnableCPUSkinning, bRecreateRenderStateImmediately);
		FlushRenderingCommands();

		const FSkeletalMeshObject* MeshObject = Component.MeshObject;
		if (MeshObject == nullptr || !MeshObject->IsCPUSkinned())
		{
			return INDEX_NONE;
		}

		OutVertices = static_cast<const FSkeletalMeshObjectCPUSkin*>(MeshObject)->GetCachedFinalVertices();
		return MeshObject->GetLOD();
	}

	void TestVerticesMatch(FAutomationTestBase& Test, const FString& CaseName, const TArray<FFinalSkinVertex>& Legacy, const TArray<FFinalSkinVertex>& Kernel, uint32 NumTexCoords)
	{
		if (!Test.TestEqual(*FString::Printf(TEXT("%s: vertex count"), *CaseName), Kernel.Num(), Legacy.Num()))
		{
			return;
		}

		int32 NumMismatches = 0;
		float MaxPositionError = 0.0f;
		float MinNormalDot = 1.0f;
		float MinTangentXDot = 1.0f;
		for (int32 VertexIndex = 0; VertexIndex < Legacy.Num(); ++VertexIndex)
		{
			const FFinalSkinVertex& A = Legacy[VertexIndex];
			const FFinalSkinVertex& B = Kernel[VertexIndex];

			const float PositionError = FVector3f::Distance(A.Position, B.Position);
			const float NormalDot = A.TangentZ.ToFVector3f().GetSafeNormal() | B.TangentZ.ToFVector3f().GetSafeNormal();
			const float TangentXDot = A.TangentX.ToFVector3f().GetSafeNormal() | B.TangentX.ToFVector3f().GetSafeNormal();
			MaxPositionError = FMath::Max(MaxPositionError, PositionError);
			MinNormalDot = FMath::Min(MinNormalDot, NormalDot);
			MinTangentXDot = FMath::Min(MinTangentXDot, TangentXDot);

			bool bUVsMatch = true;
			for (uint32 UVIndex = 0; UVIndex < NumTexCoords; ++UVIndex)
			{
				bUVsMatch &= A.TextureCoordinates[UVIndex] == B.TextureCoordinates[UVIndex];
			}

			const bool bHandednessMatches = A.TangentZ.Vector.W == B.TangentZ.Vector.W;
			const bool bMatches = PositionError <= PositionTolerance && NormalDot >= MinTangentDot && TangentXDot >= MinTangentDot && bHandednessMatches && bUVsMatch;
			if (!bMatches && NumMismatches++ < 8)
			{
				Test.AddError(FString::Printf(TEXT("%s: vertex %d differs (position error %f, normal dot %f, tangent dot %f, handedness match %d, UVs match %d)"),
					*CaseName, VertexIndex, PositionError, NormalDot, TangentXDot, bHandednessMatches ? 1 : 0, bUVsMatch ? 1 : 0));
			}
		}

		Test.AddInfo(FString::Printf(TEXT("%s: %d vertices, %d mismatches, max position error %f, min normal dot %f, min tangent dot %f"),
			*CaseName, Legacy.Num(), NumMismatches, MaxPositionError, MinNormalDot, MinTangentXDot));
	}

	/** Skins the component both ways at the legacy object's LOD and compares. */
	void RunCase(FAutomationTestBase& Test, const FString& CaseName, USkinnedMeshComponent& Component)
	{
		TArray<FFinalSkinVertex> Legacy;
		const int32 LODIndex = SkinWithLegacyObject(Component, Legacy);
		if (!Test.TestNotEqual(*FString::Printf(TEXT("%s: the legacy CPU object skinned a LOD"), *CaseName), LODIndex, int32(INDEX_NONE)))
		{
			return;
		}

		TArray<FFinalSkinVertex> Kernel;
		SkinWithKernel(Component, LODIndex, Kernel);

		const FStaticMeshVertexBuffer& StaticMeshVertexBuffer = Component.GetSkeletalMeshRenderData()->LODRenderData[LODIndex].StaticVertexBuffers.StaticMeshVertexBuffer;
		TestVerticesMatch(Test, CaseName, Legacy, Kernel, StaticMeshVertexBuffer.GetNumTexCoords());

		const bool bEnableCPUSkinning = false;
		const bool bRecreateRenderStateImmediately = true;
		Component.SetCPUSkinningEnabled(bEnableCPUSkinning, bRecreateRenderStateImmediately);
	}

	UPoseableMeshComponent* AddPoseableComponent(UWorld& World, USkeletalMesh& SkeletalMesh)
	{
		UPoseableMeshComponent* Component = NewObject<UPoseableMeshComponent>(&World, NAME_None, RF_Transient);
		Component->SetSkinnedAssetAndUpdate(&SkeletalMesh);
		Component->RegisterComponentWithWorld(&World);
		return Component;
	}

	/** Bends every non-root bone so that blended vertices move off the reference pose. */
	void PoseAllBones(UPoseableMeshComponent& Component)
	{
		const FReferenceSkeleton& RefSkeleton = Component.GetSkinnedAsset()->GetRefSkeleton();
		for (int32 BoneIndex = 1; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
		{
			const FName BoneName = RefSkeleton.GetBoneName(BoneIndex);
			FTransform BoneTransform = Component.GetBoneTransformByName(BoneName, EBoneSpaces::ComponentSpace);
			BoneTransform.ConcatenateRotation(FQuat(FVector(1.0, 0.5, 0.25).GetSafeNormal(), FMath::DegreesToRadians(10.0 * BoneIndex)));
			BoneTransform.AddToTranslation(FVector(1.0, -2.0, 3.0) * BoneIndex);
			Component.SetBoneTransformByName(BoneName, BoneTransform, EBoneSpaces::ComponentSpace);
		}

		Component.RefreshBoneTransforms();
	}

	/** Moves every vertex fully onto its first influence, as skeleton bone indices. */
	TArray<FSkelMeshSkinWeightInfo> MakeRigidSkinWeights(const FSkeletalMeshLODRenderData& LODData)
	{
		TArray<FSkelMeshSkinWeightInfo> Weights;
		Weights.SetNumZeroed(LODData.GetNumVertices());
		for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
		{
			for (uint32 SectionVertexIndex = 0; SectionVertexIndex < Section.NumVertices; ++SectionVertexIndex)
			{
				const uint32 VertexIndex = Section.BaseVertexIndex + SectionVertexIndex;
				const int32 SectionBoneIndex = LODData.SkinWeightVertexBuffer.GetBoneIndex(VertexIndex, 0);
				Weights[VertexIndex].Bones[0] = Section.BoneMap[SectionBoneIndex];
				Weights[VertexIndex].Weights[0] = 255;
			}
		}

		return Weights;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCPUSkinningParityWithLegacyCPUObjectTest,
	"System.Engine.SkinnedMesh.CPUSkinning.ParityWithLegacyCPUObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCPUSkinningParityWithLegacyCPUObjectTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render, so no legacy CPU object is created."));
		return true;
	}

	// No engine skeletal mesh carries these, so they are not covered here.
	AddInfo(TEXT("Not covered (no engine asset): cloth (sim LOD == / != skin LOD, collapsed tangents), skin weight profiles (render-side on / off), Nanite skeletal mesh, overlapping morphs / weight > 1, streamed-out LOD."));

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::EditorPreview))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld& World = *WorldWrapper.GetTestWorld();

	for (const TCHAR* MeshPath : TestMeshPaths)
	{
		USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, MeshPath);
		if (!TestNotNull(*FString::Printf(TEXT("%s loads"), MeshPath), SkeletalMesh) || !TestNotNull(*FString::Printf(TEXT("%s has render data"), MeshPath), SkeletalMesh->GetResourceForRendering()))
		{
			continue;
		}

		const FSkeletalMeshLODRenderData& LOD0 = SkeletalMesh->GetResourceForRendering()->LODRenderData[0];
		AddInfo(FString::Printf(TEXT("%s: %d bones, max %d influences, %d UV sets, full precision UVs %d, %d morph targets"),
			MeshPath, SkeletalMesh->GetRefSkeleton().GetNum(), LOD0.SkinWeightVertexBuffer.GetMaxBoneInfluences(),
			LOD0.StaticVertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords(), LOD0.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs() ? 1 : 0,
			SkeletalMesh->GetMorphTargets().Num()));

		// Reference pose.
		{
			UPoseableMeshComponent* Component = AddPoseableComponent(World, *SkeletalMesh);
			RunCase(*this, FString::Printf(TEXT("%s reference pose"), MeshPath), *Component);
			Component->UnregisterComponent();
		}

		// Posed: every influence count the asset has is blended.
		{
			UPoseableMeshComponent* Component = AddPoseableComponent(World, *SkeletalMesh);
			PoseAllBones(*Component);
			RunCase(*this, FString::Printf(TEXT("%s posed"), MeshPath), *Component);
			Component->UnregisterComponent();
		}

		// Component skin weight override.
		{
			UPoseableMeshComponent* Component = AddPoseableComponent(World, *SkeletalMesh);
			Component->SetSkinWeightOverride(0, MakeRigidSkinWeights(LOD0));
			PoseAllBones(*Component);
			RunCase(*this, FString::Printf(TEXT("%s skin weight override"), MeshPath), *Component);
			Component->UnregisterComponent();
		}

		// Follower of a posed leader: no component space transforms of its own.
		{
			UPoseableMeshComponent* Leader = AddPoseableComponent(World, *SkeletalMesh);
			UPoseableMeshComponent* Follower = AddPoseableComponent(World, *SkeletalMesh);
			Follower->SetLeaderPoseComponent(Leader);
			PoseAllBones(*Leader);
			Follower->RefreshBoneTransforms();
			RunCase(*this, FString::Printf(TEXT("%s follower"), MeshPath), *Follower);
			Follower->UnregisterComponent();
			Leader->UnregisterComponent();
		}

		// One morph target at weight <= 1, when the asset has one.
		if (UMorphTarget* MorphTarget = SkeletalMesh->GetMorphTargets().IsEmpty() ? nullptr : SkeletalMesh->GetMorphTargets()[0].Get())
		{
			USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(&World, NAME_None, RF_Transient);
			Component->SetSkeletalMeshAsset(SkeletalMesh);
			Component->RegisterComponentWithWorld(&World);
			Component->SetMorphTarget(MorphTarget->GetFName(), 0.75f);
			Component->RefreshBoneTransforms();
			RunCase(*this, FString::Printf(TEXT("%s morph %s at 0.75"), MeshPath, *MorphTarget->GetName()), *Component);
			TestTrue(*FString::Printf(TEXT("%s: morph %s was active"), MeshPath, *MorphTarget->GetName()), Component->ActiveMorphTargets.Contains(MorphTarget));
			Component->UnregisterComponent();
		}
		else
		{
			AddInfo(FString::Printf(TEXT("%s: no morph target, the single morph case is skipped."), MeshPath));
		}
	}

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
