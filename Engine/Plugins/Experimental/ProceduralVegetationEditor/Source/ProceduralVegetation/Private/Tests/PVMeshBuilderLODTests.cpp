// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "BoneWeights.h"
#include "PVCustomVersion.h"
#include "SkeletalMeshAttributes.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"

#include "Facades/PVAttributesNames.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVAttributesHelper.h"

#include "Implementations/PVBoneBuilder.h"
#include "Implementations/PVMeshBuilder.h"

#include "Tests/PVLODTestFixtures.h"
#include "Tests/PVTestsCommon.h"

#include "Utils/PVAttributes.h"

#if WITH_EDITOR
#include "Nodes/PVMeshBuilderSettings.h"
#endif

#define PV_MESH_LOD_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(MeshLOD, TestName)

namespace PVMeshBuilderLODTests
{
	using namespace PVTestFixtures;
	using UE::Geometry::FDynamicMesh3;

	static TArray<int32> CollectHardPointIndices(const FManagedArrayCollection& InCollection)
	{
		const PV::FPointNjordPixelIndexAttributeConstView NjordPixelIndex = PV::FPointNjordPixelIndexAttribute::FindAttribute(InCollection);

		TArray<int32> HardPoints;
		for (int32 PointIndex = 0; PointIndex < NjordPixelIndex.Num(); ++PointIndex)
		{
			if (PV::AttributesHelper::IsOriginalSkeletonPoint(NjordPixelIndex[PointIndex]))
			{
				HardPoints.Add(PointIndex);
			}
		}

		return HardPoints;
	}

	static int32 NumPoints(const FPVLODData& InLOD)
	{
		return InLOD.GetSkeletonCollection().NumElements(PV::GroupNames::PointGroup);
	}
}

PV_MESH_LOD_TEST(SharedNoiseKeepsHardPointsAlignedAcrossLODs)
{
	using namespace PVMeshBuilderLODTests;

	const FPVMeshBuilderParams Params = MakeParams();

	FPVMeshBuilderParams UnnoisedParams = Params;
	UnnoisedParams.SkeletonShaping.Entries.Reset();

	FManagedArrayCollection NoisedBase;
	UTEST_TRUE("Noised base skeleton built", BuildBase(Params, NoisedBase));

	FManagedArrayCollection UnnoisedBase;
	UTEST_TRUE("Unnoised base skeleton built", BuildBase(UnnoisedParams, UnnoisedBase));

	const TArray<int32> HardPoints = CollectHardPointIndices(NoisedBase);
	UTEST_TRUE("Base skeleton carries hard points", HardPoints.Num() > 1);

	const PV::FPointPositionAttributeConstView NoisedPositions = PV::FPointPositionAttribute::FindAttribute(NoisedBase);
	const PV::FPointPositionAttributeConstView UnnoisedPositions = PV::FPointPositionAttribute::FindAttribute(UnnoisedBase);
	UTEST_EQUAL("Noise leaves the point count alone", NoisedPositions.Num(), UnnoisedPositions.Num());

	int32 NumDisplacedHardPoints = 0;
	for (const int32 PointIndex : HardPoints)
	{
		NumDisplacedHardPoints += NoisedPositions[PointIndex] == UnnoisedPositions[PointIndex] ? 0 : 1;
	}
	UTEST_TRUE("Noise displaced at least one hard point", NumDisplacedHardPoints > 0);

	const TArray<FPVMeshBuilderLODParams> LODParams = {
		MakeLODParams(0.0f, 0.0f),
		MakeLODParams(0.03f, 0.5f),
		MakeLODParams(0.05f, 1.0f)
	};

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain built", GenerateChain(Params, LODParams, LODs));
	UTEST_EQUAL("LOD count", LODs.Num(), LODParams.Num());

	const PV::FPointPositionAttributeConstView ReferencePositions =
		PV::FPointPositionAttribute::FindAttribute(LODs[0].GetSkeletonCollection());
	UTEST_TRUE("LOD 0 carries point positions", ReferencePositions.IsValid());

	for (int32 LODIndex = 1; LODIndex < LODs.Num(); ++LODIndex)
	{
		const PV::FPointPositionAttributeConstView Positions =
			PV::FPointPositionAttribute::FindAttribute(LODs[LODIndex].GetSkeletonCollection());
		UTEST_EQUAL("Every LOD derives from the same point set", Positions.Num(), ReferencePositions.Num());

		int32 NumMisalignedHardPoints = 0;
		for (const int32 PointIndex : HardPoints)
		{
			NumMisalignedHardPoints += Positions[PointIndex] == ReferencePositions[PointIndex] ? 0 : 1;
		}
		UTEST_EQUAL("Hard points sit at the same position in every LOD", NumMisalignedHardPoints, 0);
	}

	return true;
}

PV_MESH_LOD_TEST(GeneratesOneLODPerParamsEntry)
{
	using namespace PVMeshBuilderLODTests;

	const FPVMeshBuilderParams Params = MakeParams();

	const TArray<FPVMeshBuilderLODParams> LODParams = {
		MakeLODParams(0.0f, 0.0f),
		MakeLODParams(0.02f, 0.4f),
		MakeLODParams(0.05f, 0.9f)
	};

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain built", GenerateChain(Params, LODParams, LODs));
	UTEST_EQUAL("One LOD per params entry", LODs.Num(), LODParams.Num());

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		UTEST_TRUE("LOD carries a skeleton and a mesh", LODs[LODIndex].IsValid());
		UTEST_TRUE("LOD skeleton carries points", NumPoints(LODs[LODIndex]) > 0);
		UTEST_TRUE("LOD mesh carries triangles", LODs[LODIndex].Mesh->TriangleCount() > 0);
	}

	TArray<FPVLODData> NoLODs;
	UTEST_TRUE("Chain built", GenerateChain(Params, TArray<FPVMeshBuilderLODParams>(), NoLODs));
	UTEST_EQUAL("An empty params array builds nothing", NoLODs.Num(), 0);

	return true;
}

PV_MESH_LOD_TEST(ReductionKeepsPointCountAndDropsTriangles)
{
	using namespace PVMeshBuilderLODTests;

	const TArray<FPVMeshBuilderLODParams> LODParams = {
		MakeLODParams(0.0f, 0.0f),
		MakeLODParams(0.05f, 1.0f)
	};

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain built", GenerateChain(MakeParams(), LODParams, LODs));
	UTEST_EQUAL("LOD count", LODs.Num(), 2);
	UTEST_TRUE("LOD 0 carries a skeleton and a mesh", LODs[0].IsValid());
	UTEST_TRUE("LOD 1 carries a skeleton and a mesh", LODs[1].IsValid());

	UTEST_TRUE("LOD 0 skeleton carries points", NumPoints(LODs[0]) > 0);
	UTEST_EQUAL("Reduction removes no points from the collection", NumPoints(LODs[1]), NumPoints(LODs[0]));

	UTEST_TRUE("LOD 0 is meshed", LODs[0].Mesh->TriangleCount() > 0);
	UTEST_TRUE("Heavier reduction still emits geometry", LODs[1].Mesh->TriangleCount() > 0);
	UTEST_TRUE("Heavier reduction emits fewer triangles", LODs[1].Mesh->TriangleCount() < LODs[0].Mesh->TriangleCount());

	return true;
}

PV_MESH_LOD_TEST(LODZeroDoesNotDependOnTheRestOfTheChain)
{
	using namespace PVMeshBuilderLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const FPVMeshBuilderLODParams FirstLODParams = MakeLODParams(0.0f, 0.0f);

	TArray<FPVLODData> Chain;
	UTEST_TRUE("Chain built", GenerateChain(Params, { FirstLODParams, MakeLODParams(0.05f, 1.0f) }, Chain));

	TArray<FPVLODData> Single;
	UTEST_TRUE("Single LOD built", GenerateChain(Params, { FirstLODParams }, Single));

	UTEST_EQUAL("Chain LOD count", Chain.Num(), 2);
	UTEST_EQUAL("Single LOD count", Single.Num(), 1);
	UTEST_TRUE("Chain LOD 0 carries a skeleton and a mesh", Chain[0].IsValid());
	UTEST_TRUE("Single LOD carries a skeleton and a mesh", Single[0].IsValid());

	UTEST_EQUAL("Skeleton point count", NumPoints(Chain[0]), NumPoints(Single[0]));
	UTEST_EQUAL("Material slot count", Chain[0].MaterialPaths.Num(), Single[0].MaterialPaths.Num());

	const FDynamicMesh3& ChainMesh = *Chain[0].Mesh;
	const FDynamicMesh3& SingleMesh = *Single[0].Mesh;
	UTEST_EQUAL("Vertex count", ChainMesh.VertexCount(), SingleMesh.VertexCount());
	UTEST_EQUAL("Triangle count", ChainMesh.TriangleCount(), SingleMesh.TriangleCount());
	UTEST_EQUAL("Vertex id range", ChainMesh.MaxVertexID(), SingleMesh.MaxVertexID());

	int32 NumMismatchedVertices = 0;
	for (const int32 VertexID : ChainMesh.VertexIndicesItr())
	{
		if (!SingleMesh.IsVertex(VertexID) || ChainMesh.GetVertex(VertexID) != SingleMesh.GetVertex(VertexID))
		{
			++NumMismatchedVertices;
		}
	}
	UTEST_EQUAL("Every LOD 0 vertex matches the single-LOD build", NumMismatchedVertices, 0);

	int32 NumMismatchedTriangles = 0;
	for (const int32 TriangleID : ChainMesh.TriangleIndicesItr())
	{
		if (!SingleMesh.IsTriangle(TriangleID) || ChainMesh.GetTriangle(TriangleID) != SingleMesh.GetTriangle(TriangleID))
		{
			++NumMismatchedTriangles;
		}
	}
	UTEST_EQUAL("Every LOD 0 triangle matches the single-LOD build", NumMismatchedTriangles, 0);

	return true;
}

PV_MESH_LOD_TEST(BonesSkinEveryLOD)
{
	using namespace PVMeshBuilderLODTests;

	const FPVMeshBuilderParams Params = MakeParams();

	FManagedArrayCollection BaseSkeleton;
	UTEST_TRUE("Base skeleton built", BuildBase(Params, BaseSkeleton));

	FManagedArrayCollection OriginalSkeleton;
	UTEST_TRUE("Original skeleton recreated", FPVBoneBuilder::RecreateOriginalSkeleton(BaseSkeleton, OriginalSkeleton));
	UTEST_TRUE("Bone hierarchy built", FPVBoneBuilder::CreateBones(OriginalSkeleton, FPVBoneBuilderParams()));

	const int32 NumBones = OriginalSkeleton.NumElements(PV::GroupNames::BonesGroup);
	UTEST_TRUE("Recreated skeleton carries a Bones group", NumBones > 0);

	const TArray<FPVMeshBuilderLODParams> LODParams = {
		MakeLODParams(0.0f, 0.0f),
		MakeLODParams(0.05f, 1.0f)
	};

	TArray<FPVLODData> LODs;
	const FManagedArrayCollection EmptyPlantProfile;
	FPVMeshBuilder::GenerateMeshLODs(MoveTemp(BaseSkeleton), EmptyPlantProfile, Params, LODParams, LODs);
	UTEST_EQUAL("LOD count", LODs.Num(), LODParams.Num());

	UTEST_TRUE("Every LOD skinned", FPVBoneBuilder::SkinLODs(OriginalSkeleton, LODs));

	int32 NumOutOfRangeBoneIndices = 0;
	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FDynamicMesh3& Mesh = *LODs[LODIndex].Mesh;
		UTEST_NOT_NULL("LOD mesh carries an attribute set", Mesh.Attributes());

		const UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* SkinWeights =
			Mesh.Attributes()->GetSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName);
		UTEST_NOT_NULL("LOD mesh carries skin weights", SkinWeights);

		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			UE::AnimationCore::FBoneWeights Weights;
			SkinWeights->GetValue(VertexID, Weights);
			for (int32 WeightIndex = 0; WeightIndex < Weights.Num(); ++WeightIndex)
			{
				NumOutOfRangeBoneIndices += static_cast<int32>(Weights[WeightIndex].GetBoneIndex()) < NumBones ? 0 : 1;
			}
		}
	}
	UTEST_EQUAL("Every skin weight names a bone of the hierarchy", NumOutOfRangeBoneIndices, 0);

	return true;
}

PV_MESH_LOD_TEST(EmptyMaterialSetupsMeshToTheDefaultMaterial)
{
	using namespace PVMeshBuilderLODTests;

	FPVMeshBuilderParams Params = MakeParams();
	Params.MaterialDetails.MaterialSetups.Reset();

	FManagedArrayCollection BaseSkeleton;
	UTEST_TRUE("Base skeleton built", BuildBase(Params, BaseSkeleton));

	const TArray<FPVMeshBuilderLODParams> LODParams = {
		MakeLODParams(0.0f, 0.0f),
		MakeLODParams(0.05f, 1.0f)
	};

	TArray<FPVLODData> LODs;
	const FManagedArrayCollection EmptyPlantProfile;
	FPVMeshBuilder::GenerateMeshLODs(MoveTemp(BaseSkeleton), EmptyPlantProfile, Params, LODParams, LODs);
	UTEST_EQUAL("LOD count", LODs.Num(), LODParams.Num());

	const FSoftObjectPath DefaultMaterialPath(UMaterial::GetDefaultMaterial(MD_Surface));

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);
		const FPVLODData& LOD = LODs[LODIndex];

		UTEST_TRUE(What + TEXT(" carries a mesh"), LOD.Mesh.IsValid());
		UTEST_TRUE(What + TEXT(" meshed some geometry"), LOD.Mesh->TriangleCount() > 0);

		UTEST_EQUAL(What + TEXT(" holds one material slot"), LOD.MaterialPaths.Num(), 1);
		UTEST_EQUAL(What + TEXT(" falls back to the default material"), LOD.MaterialPaths[0], DefaultMaterialPath);
	}

	return true;
}

#if WITH_EDITOR

PV_MESH_LOD_TEST(MigrationSeedsLODsFromDeprecatedMeshDetails)
{
	UPVMeshBuilderSettings* Settings = NewObject<UPVMeshBuilderSettings>();
	Settings->UserDataVersion = FPVCustomVersion::MesherLODArray - 1;

	FPVMeshBuilderMeshDetailParams& Deprecated = Settings->MesherSettings.MeshDetails_DEPRECATED;
	Deprecated.PointRemoval = 0.07f;
	Deprecated.SegmentReduction = 0.6f;
	Deprecated.MinDivisions = 9;
	Deprecated.SkeletonResolution_DEPRECATED = 42;

	Settings->PostLoad();

	UTEST_EQUAL("One LOD seeded", Settings->LODSettings.LODs.Num(), 1);
	UTEST_EQUAL("Point removal carried over", Settings->LODSettings.LODs[0].MeshDetails.PointRemoval, 0.07f);
	UTEST_EQUAL("Segment reduction carried over", Settings->LODSettings.LODs[0].MeshDetails.SegmentReduction, 0.6f);
	UTEST_EQUAL("Min divisions carried over", Settings->LODSettings.LODs[0].MeshDetails.MinDivisions, 9);
	UTEST_EQUAL("Skeletal resolution moved to the chain", Settings->LODSettings.SkeletonResolution, 42);

	return true;
}

PV_MESH_LOD_TEST(MigrationSkippedOnCurrentVersion)
{
	UPVMeshBuilderSettings* Settings = NewObject<UPVMeshBuilderSettings>();
	Settings->UserDataVersion = FPVCustomVersion::LatestVersion;

	FPVMeshBuilderMeshDetailParams& Deprecated = Settings->MesherSettings.MeshDetails_DEPRECATED;
	Deprecated.PointRemoval = 0.07f;
	Deprecated.SkeletonResolution_DEPRECATED = 42;

	Settings->PostLoad();

	UTEST_TRUE("Nothing seeded", Settings->LODSettings.LODs.IsEmpty());
	UTEST_EQUAL("Chain resolution untouched",
		Settings->LODSettings.SkeletonResolution, PV::Mesher::DefaultSkeletonResolution);

	return true;
}

PV_MESH_LOD_TEST(MigrationLeavesAuthoredLODsAlone)
{
	UPVMeshBuilderSettings* Settings = NewObject<UPVMeshBuilderSettings>();
	Settings->UserDataVersion = FPVCustomVersion::MesherLODArray - 1;
	Settings->LODSettings.LODs.AddDefaulted(2);
	Settings->LODSettings.LODs[0].MeshDetails.PointRemoval = 0.01f;
	Settings->LODSettings.LODs[1].MeshDetails.PointRemoval = 0.09f;
	Settings->LODSettings.SkeletonResolution = 7;
	Settings->MesherSettings.MeshDetails_DEPRECATED.PointRemoval = 0.07f;
	Settings->MesherSettings.MeshDetails_DEPRECATED.SkeletonResolution_DEPRECATED = 42;

	Settings->PostLoad();

	UTEST_EQUAL("Authored LOD count kept", Settings->LODSettings.LODs.Num(), 2);
	UTEST_EQUAL("Authored LOD 0 kept", Settings->LODSettings.LODs[0].MeshDetails.PointRemoval, 0.01f);
	UTEST_EQUAL("Authored LOD 1 kept", Settings->LODSettings.LODs[1].MeshDetails.PointRemoval, 0.09f);
	UTEST_EQUAL("Authored resolution kept", Settings->LODSettings.SkeletonResolution, 7);

	return true;
}

#endif // WITH_EDITOR

#undef PV_MESH_LOD_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
