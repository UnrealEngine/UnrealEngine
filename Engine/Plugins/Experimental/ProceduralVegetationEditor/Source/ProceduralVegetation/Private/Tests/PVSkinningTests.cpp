// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "BoneWeights.h"
#include "SkeletalMeshAttributes.h"

#include "DataTypes/PVLODData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"

#include "Facades/PVBoneFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVMeshBuffer.h"

#include "Implementations/PVBoneBuilder.h"

#include "Tests/PVLODTestFixtures.h"
#include "Tests/PVTestsCommon.h"

#include "Utils/PVAttributes.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

#define PV_SKINNING_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(Skinning, TestName)

namespace PVSkinningTests
{
	using namespace PV::Export;
	using namespace PVTestFixtures;
	using PV::Facades::FBoneNode;
	using UE::AnimationCore::FBoneWeights;
	using UE::Geometry::FDynamicMesh3;
	using UE::Geometry::FIndex3i;

	constexpr double PositionTolerance = 0.01;

	// The bone the layout falls back to, and also the trunk's first bone.
	constexpr int32 RootBoneIndex = 0;

	// Largest number of influences one vertex may resolve to.
	constexpr int32 MaxInfluencesPerVertex = 2;

	// Function-local, because an FSoftObjectPath global is dynamically initialised.
	static const FSoftObjectPath& GetBarkPath()
	{
		static const FSoftObjectPath Path(TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial"));
		return Path;
	}

	struct FFanVertex
	{
		FVector3d Position;
		int32 BranchId = 0;
		int32 BranchPointId = 0;
	};

	static FPVMeshBuffer MakeNonManifoldFan(const TConstArrayView<FFanVertex> InVertices)
	{
		FPVMeshBuffer Buffer;
		Buffer.DisableBones();

		const int32 MaterialID = Buffer.AddUniqueMaterial(GetBarkPath());
		const int32 NumVertices = InVertices.Num();

		Buffer.SetNumVertices(NumVertices);
		Buffer.SetNumVertexInstances(NumVertices);
		Buffer.SetNumUVChannels(1);

		TArray<FVector2d>& Channel = Buffer.GetUVs(0);
		Channel.SetNum(NumVertices);

		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			Buffer.SetVertexPosition(VertexIndex, InVertices[VertexIndex].Position);

			FPVMeshVertexInstance Instance;
			Instance.ParentVertex = VertexIndex;
			Instance.Normal = FVector3d::UpVector;
			Instance.Tangent = FVector4d(1.0, 0.0, 0.0, 1.0);
			Buffer.SetVertexInstance(VertexIndex, Instance);

			Channel[VertexIndex] = FVector2d(VertexIndex, VertexIndex);
		}

		constexpr int32 NumFanTriangles = 3;
		constexpr FIndex3i FanTriangles[NumFanTriangles] = {{0, 1, 2}, {1, 0, 3}, {0, 1, 4}};
		Buffer.SetNumTriangles(NumFanTriangles);
		for (int32 TriangleIndex = 0; TriangleIndex < NumFanTriangles; ++TriangleIndex)
		{
			FPVMeshTriangle Triangle;
			Triangle.Indices = FanTriangles[TriangleIndex];
			Triangle.VertexInstanceIndices = FanTriangles[TriangleIndex];
			Triangle.UVIndices[0] = FanTriangles[TriangleIndex];
			Triangle.UVIndices[1] = FIndex3i::Invalid();
			Triangle.UVIndices[2] = FIndex3i::Invalid();
			Triangle.MaterialID = MaterialID;
			Buffer.SetTriangle(TriangleIndex, Triangle);
		}

		return Buffer;
	}

	static TSharedRef<FDynamicMesh3> MakeUnlabelledTriangle()
	{
		const TSharedRef<FDynamicMesh3> Mesh = MakeShared<FDynamicMesh3>();
		Mesh->EnableAttributes();

		const int32 VertexA = Mesh->AppendVertex(FVector3d(0.0, 0.0, 0.0));
		const int32 VertexB = Mesh->AppendVertex(FVector3d(1.0, 0.0, 0.0));
		const int32 VertexC = Mesh->AppendVertex(FVector3d(0.0, 1.0, 0.0));
		Mesh->AppendTriangle(VertexA, VertexB, VertexC);

		return Mesh;
	}

	static int32 FindSourceVertex(const TConstArrayView<FFanVertex> InVertices, const FVector3d& InPosition)
	{
		for (int32 VertexIndex = 0; VertexIndex < InVertices.Num(); ++VertexIndex)
		{
			if (InVertices[VertexIndex].Position.Equals(InPosition, PositionTolerance))
			{
				return VertexIndex;
			}
		}

		return INDEX_NONE;
	}

	static bool BuildBones(const FManagedArrayCollection& InRefinedSkeleton, FManagedArrayCollection& OutOriginalSkeleton, TArray<PV::Facades::FBoneNode>& OutBones)
	{
		if (!FPVBoneBuilder::RecreateOriginalSkeleton(InRefinedSkeleton, OutOriginalSkeleton)
			|| !FPVBoneBuilder::CreateBones(OutOriginalSkeleton, FPVBoneBuilderParams()))
		{
			return false;
		}

		OutBones = PV::Facades::FBoneFacade(OutOriginalSkeleton).GetBoneDataFromCollection();

		return !OutBones.IsEmpty();
	}

	struct FInfluenceCensus
	{
		int32 NumVertices = 0;

		int32 NumVerticesOffTheRoot = 0;

		int32 NumVerticesBlendingTwoBones = 0;

		TSet<int32> BonesReferenced;

		TSet<int32> BlendRatios;
	};

	static void CensusInfluences(FAutomationTestBase& InTest, const FBoneWeights& InWeights, TConstArrayView<PV::Facades::FBoneNode> InBones,
	                             const int32 InBranchId, const FString& InWhat, FInfluenceCensus& InOutCensus)
	{
		InTest.TestTrue(InWhat + TEXT(" resolved at least one influence"), InWeights.Num() > 0);
		InTest.TestTrue(InWhat + TEXT(" stays inside the rig's influence budget"), InWeights.Num() <= MaxInfluencesPerVertex);

		++InOutCensus.NumVertices;

		float DominantWeight = 0.0f;
		bool bIsOffTheRoot = false;
		for (int32 InfluenceIndex = 0; InfluenceIndex < InWeights.Num(); ++InfluenceIndex)
		{
			const int32 BoneIndex = static_cast<int32>(InWeights[InfluenceIndex].GetBoneIndex());
			const FString What = FString::Printf(TEXT("%s influence %d"), *InWhat, InfluenceIndex);

			InTest.TestTrue(What + TEXT(" names a bone of the hierarchy"), InBones.IsValidIndex(BoneIndex));
			if (!InBones.IsValidIndex(BoneIndex))
			{
				return;
			}

			InTest.TestTrue(What + TEXT(" names a bone of the vertex's own branch, or the fallback root"),
				BoneIndex == RootBoneIndex || InBones[BoneIndex].BranchIndex == InBranchId);

			InOutCensus.BonesReferenced.Add(BoneIndex);
			bIsOffTheRoot |= BoneIndex != RootBoneIndex && InBones[BoneIndex].BranchIndex == InBranchId;
			DominantWeight = FMath::Max(DominantWeight, InWeights[InfluenceIndex].GetWeight());
		}

		InOutCensus.NumVerticesOffTheRoot += bIsOffTheRoot ? 1 : 0;

		if (InWeights.Num() >= 2)
		{
			++InOutCensus.NumVerticesBlendingTwoBones;
			InOutCensus.BlendRatios.Add(FMath::RoundToInt32(DominantWeight * 100.0f));
		}
	}

	static const UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* GetSkinWeights(const FDynamicMesh3& InMesh)
	{
		return InMesh.HasAttributes()
			? InMesh.Attributes()->GetSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName)
			: nullptr;
	}
}

PV_SKINNING_TEST(BranchIdsPropagateToVerticesSplitForNonManifoldTopology)
{
	using namespace PVSkinningTests;

	FManagedArrayCollection RefinedSkeleton;
	UTEST_TRUE("Refined skeleton built", BuildBase(MakeParams(), RefinedSkeleton));

	FManagedArrayCollection OriginalSkeleton;
	TArray<PV::Facades::FBoneNode> Bones;
	UTEST_TRUE("Bones built", BuildBones(RefinedSkeleton, OriginalSkeleton, Bones));

	const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(RefinedSkeleton);
	UTEST_TRUE("The refined skeleton carries branch points", BranchPoints.IsValid());
	UTEST_EQUAL("The mock tree's branch count", BranchPoints.Num(), 4);
	for (int32 BranchIndex = 0; BranchIndex < BranchPoints.Num(); ++BranchIndex)
	{
		UTEST_TRUE("Every branch carries points to address", BranchPoints[BranchIndex].Num() >= 2);
	}

	const TArray<FFanVertex> FanVertices = {
		{FVector3d(0.0, 0.0, 0.0), 2, BranchPoints[2].Num() - 1},
		{FVector3d(100.0, 0.0, 0.0), 3, BranchPoints[3].Num() - 1},
		{FVector3d(0.0, 100.0, 0.0), 0, 0},
		{FVector3d(0.0, -100.0, 0.0), 1, 1},
		{FVector3d(0.0, 0.0, 100.0), 0, BranchPoints[0].Num() - 1}
	};

	TArray<int32> VertexBranchIds;
	TArray<int32> VertexBranchPointIds;
	VertexBranchIds.Reserve(FanVertices.Num());
	VertexBranchPointIds.Reserve(FanVertices.Num());
	for (const FFanVertex& FanVertex : FanVertices)
	{
		VertexBranchIds.Add(FanVertex.BranchId);
		VertexBranchPointIds.Add(FanVertex.BranchPointId);
	}

	const FPVMeshBuffer Fan = MakeNonManifoldFan(FanVertices);

	FCopyToDynamicMeshOptions CopyOptions;
	CopyOptions.bForceEmpty = true;
	CopyOptions.bCopyBones = false;
	CopyOptions.VertexIntAttributes.Add(PV::MeshVertexBranchIdsAttribute.AttributeName, VertexBranchIds);
	CopyOptions.VertexIntAttributes.Add(PV::MeshVertexBranchPointIdsAttribute.AttributeName, VertexBranchPointIds);

	TArray<FPVLODData> LODs;
	FPVLODData& LOD = LODs.AddDefaulted_GetRef();
	LOD.Skeleton = MakeShared<FManagedArrayCollection>(RefinedSkeleton);
	LOD.Mesh = MakeShared<FDynamicMesh3>();
	Fan.CopyToDynamicMesh(*LOD.Mesh, CopyOptions);

	UTEST_EQUAL("The fan's non-manifold edge split two vertices", LOD.Mesh->VertexCount(), Fan.NumVertices() + 2);
	UTEST_EQUAL("And no triangle was dropped to get there", LOD.Mesh->TriangleCount(), Fan.NumTriangles());

	const PV::TDynamicMeshVertexAttributeExt<int32>* MeshBranchIds = PV::MeshVertexBranchIdsAttribute.GetAttribute(*LOD.Mesh);
	const PV::TDynamicMeshVertexAttributeExt<int32>* MeshBranchPointIds = PV::MeshVertexBranchPointIdsAttribute.GetAttribute(*LOD.Mesh);
	UTEST_NOT_NULL("The mesh carries per-vertex branch ids", MeshBranchIds);
	UTEST_NOT_NULL("The mesh carries per-vertex branch point ids", MeshBranchPointIds);

	TArray<int32> MeshVertexToSource;
	MeshVertexToSource.Init(INDEX_NONE, LOD.Mesh->MaxVertexID());
	TArray<int32> NumMeshVerticesPerSource;
	NumMeshVerticesPerSource.Init(0, FanVertices.Num());

	for (const int32 VertexID : LOD.Mesh->VertexIndicesItr())
	{
		const int32 SourceIndex = FindSourceVertex(FanVertices, LOD.Mesh->GetVertex(VertexID));
		UTEST_TRUE("Every mesh vertex maps back to a fan vertex", SourceIndex != INDEX_NONE);

		MeshVertexToSource[VertexID] = SourceIndex;
		++NumMeshVerticesPerSource[SourceIndex];

		const FString What = FString::Printf(TEXT("Mesh vertex %d"), VertexID);
		UTEST_EQUAL(What + TEXT(" inherited its branch id"), MeshBranchIds->GetValue(VertexID), FanVertices[SourceIndex].BranchId);
		UTEST_EQUAL(What + TEXT(" inherited its branch point id"),
			MeshBranchPointIds->GetValue(VertexID), FanVertices[SourceIndex].BranchPointId);
	}

	UTEST_EQUAL("The first shared vertex was duplicated once", NumMeshVerticesPerSource[0], 2);
	UTEST_EQUAL("So was the second", NumMeshVerticesPerSource[1], 2);

	UTEST_TRUE("Every LOD skinned", FPVBoneBuilder::SkinLODs(OriginalSkeleton, LODs));

	const UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* SkinWeights = GetSkinWeights(*LOD.Mesh);
	UTEST_NOT_NULL("The skinned mesh carries skin weights", SkinWeights);

	TArray<FBoneWeights> WeightsPerSource;
	WeightsPerSource.SetNum(FanVertices.Num());
	TArray<bool> bSourceSeen;
	bSourceSeen.Init(false, FanVertices.Num());

	FInfluenceCensus Census;
	for (const int32 VertexID : LOD.Mesh->VertexIndicesItr())
	{
		const int32 SourceIndex = MeshVertexToSource[VertexID];
		const FString What = FString::Printf(TEXT("Mesh vertex %d (fan vertex %d)"), VertexID, SourceIndex);

		FBoneWeights Weights;
		SkinWeights->GetValue(VertexID, Weights);
		CensusInfluences(*this, Weights, Bones, FanVertices[SourceIndex].BranchId, What, Census);

		if (!bSourceSeen[SourceIndex])
		{
			WeightsPerSource[SourceIndex] = Weights;
			bSourceSeen[SourceIndex] = true;
			continue;
		}

		UTEST_TRUE(What + TEXT(" skins identically to the vertex it was split from"), Weights == WeightsPerSource[SourceIndex]);
	}

	UTEST_FALSE("The two split vertices resolve different weights", WeightsPerSource[0] == WeightsPerSource[1]);

	return true;
}

PV_SKINNING_TEST(ARealChainSkinsToNonRootBonesOfEachVertexsOwnBranch)
{
	using namespace PVSkinningTests;

	const TArray<FPVMeshBuilderLODParams> LODParams = {
		MakeLODParams(0.0f, 0.0f),
		MakeLODParams(0.05f, 1.0f)
	};

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain built", GenerateChain(MakeParams(), LODParams, LODs));
	UTEST_EQUAL("LOD count", LODs.Num(), LODParams.Num());

	FManagedArrayCollection OriginalSkeleton;
	TArray<PV::Facades::FBoneNode> Bones;
	UTEST_TRUE("Bones built", BuildBones(LODs[0].GetSkeletonCollection(), OriginalSkeleton, Bones));

	UTEST_TRUE("The bone hierarchy is more than a root", Bones.Num() >= 4);

	UTEST_TRUE("Every LOD skinned", FPVBoneBuilder::SkinLODs(OriginalSkeleton, LODs));

	constexpr int32 MinOffRootVertexShare = 4;

	constexpr int32 MinBonesReferenced = 4;

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString LODWhat = FString::Printf(TEXT("LOD %d"), LODIndex);
		const FDynamicMesh3& Mesh = *LODs[LODIndex].Mesh;

		UTEST_TRUE(LODWhat + TEXT(" carries vertices"), Mesh.VertexCount() > 0);

		const PV::TDynamicMeshVertexAttributeExt<int32>* MeshBranchIds = PV::MeshVertexBranchIdsAttribute.GetAttribute(Mesh);
		UTEST_NOT_NULL(*(LODWhat + TEXT(" carries per-vertex branch ids")), MeshBranchIds);

		const UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* SkinWeights = GetSkinWeights(Mesh);
		UTEST_NOT_NULL(*(LODWhat + TEXT(" carries skin weights")), SkinWeights);

		FInfluenceCensus Census;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			FBoneWeights Weights;
			SkinWeights->GetValue(VertexID, Weights);

			CensusInfluences(*this, Weights, Bones, MeshBranchIds->GetValue(VertexID),
				FString::Printf(TEXT("%s vertex %d"), *LODWhat, VertexID), Census);
		}

		UTEST_EQUAL(LODWhat + TEXT(" resolved every vertex"), Census.NumVertices, Mesh.VertexCount());

		UTEST_TRUE(LODWhat + TEXT(" does not hinge its whole mesh at the root"), Census.NumVerticesOffTheRoot > 0);

		if (LODIndex > 0)
		{
			continue;
		}

		UTEST_TRUE(LODWhat + TEXT(" drives most vertices from a non-root bone of their own branch"),
			Census.NumVerticesOffTheRoot * MinOffRootVertexShare >= Census.NumVertices);
		UTEST_TRUE(LODWhat + TEXT(" spreads its vertices over the hierarchy"), Census.BonesReferenced.Num() >= MinBonesReferenced);
		UTEST_TRUE(LODWhat + TEXT(" blends vertices across two bones"), Census.NumVerticesBlendingTwoBones > 0);
		UTEST_TRUE(LODWhat + TEXT(" varies that blend rather than splitting every vertex the same way"),
			Census.BlendRatios.Num() >= 2);
	}

	return true;
}

PV_SKINNING_TEST(AMeshWithoutBranchIdsIsRejectedRatherThanSilentlyUnskinned)
{
	using namespace PVSkinningTests;

	AddExpectedErrorPlain(TEXT("per-vertex branch ids the mesher writes are missing"));
	AddExpectedErrorPlain(TEXT("Failed to skin LOD 0"));

	FManagedArrayCollection RefinedSkeleton;
	UTEST_TRUE("Refined skeleton built", BuildBase(MakeParams(), RefinedSkeleton));

	FManagedArrayCollection OriginalSkeleton;
	TArray<PV::Facades::FBoneNode> Bones;
	UTEST_TRUE("Bones built", BuildBones(RefinedSkeleton, OriginalSkeleton, Bones));

	TArray<FPVLODData> LODs;
	FPVLODData& LOD = LODs.AddDefaulted_GetRef();
	LOD.Skeleton = MakeShared<FManagedArrayCollection>(RefinedSkeleton);
	LOD.Mesh = MakeUnlabelledTriangle();

	UTEST_NULL("The mesh carries no per-vertex branch ids", PV::MeshVertexBranchIdsAttribute.GetAttribute(*LOD.Mesh));

	UTEST_FALSE("A mesh with no per-vertex branch ids is rejected", FPVBoneBuilder::SkinLODs(OriginalSkeleton, LODs));
	UTEST_NULL("And nothing was attached to it", GetSkinWeights(*LOD.Mesh));

	return true;
}

#undef PV_SKINNING_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
