// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MaterialDomain.h"

#include "Containers/BitArray.h"

#include "DataTypes/PVFoliageData.h"
#include "DataTypes/PVGrowthData.h"
#include "DataTypes/PVLODData.h"
#include "DataTypes/PVMeshData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVFoliageFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Materials/Material.h"

#include "Serialization/ArchiveCrc32.h"

#include "Tests/PVTestsCommon.h"

#include "Utils/PVAttributes.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

#define PV_MESH_DATA_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(MeshData, TestName)

namespace PVMeshDataTests
{
	using UE::Geometry::FDynamicMesh3;

	// Function-local, because an FSoftObjectPath global is dynamically initialised. Two paths to different assets.
	const FSoftObjectPath& GetBarkPath()
	{
		static const FSoftObjectPath Path(TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial"));
		return Path;
	}

	const FSoftObjectPath& GetLeafPath()
	{
		static const FSoftObjectPath Path(TEXT("/Engine/EngineMaterials/DefaultDecalMaterial.DefaultDecalMaterial"));
		return Path;
	}

	// Points in every LOD's skeleton, which is also the length of every meshed point mask.
	constexpr int32 NumSkeletonPoints = 6;

	struct FLODSpec
	{
		int32 NumTriangles = 2;

		FVector3d VertexOffset = FVector3d::ZeroVector;

		TArray<FSoftObjectPath> MaterialPaths = {GetBarkPath()};

		int32 ClearedMaskBit = INDEX_NONE;

		int32 BranchIdBase = INDEX_NONE;

		TArray<FVector3f> FoliagePivots;
	};

	FManagedArrayCollection MakeCollection(const int32 InNumPoints, const float InPositionOffset = 0.0f)
	{
		FManagedArrayCollection Collection;
		Collection.AddGroup(PV::GroupNames::PointGroup);
		Collection.AddElements(InNumPoints, PV::GroupNames::PointGroup);

		const PV::FPointPositionAttributeView Positions = PV::FPointPositionAttribute::AddAttribute(Collection);
		for (int32 PointIndex = 0; PointIndex < InNumPoints; ++PointIndex)
		{
			Positions[PointIndex] = FVector3f(InPositionOffset, 0.0f, PointIndex * 10.0f);
		}

		return Collection;
	}

	TSharedRef<FDynamicMesh3> MakeMesh(const int32 InNumTriangles, const FVector3d& InVertexOffset = FVector3d::ZeroVector)
	{
		const TSharedRef<FDynamicMesh3> Mesh = MakeShared<FDynamicMesh3>();
		Mesh->EnableAttributes();

		for (int32 TriangleIndex = 0; TriangleIndex < InNumTriangles; ++TriangleIndex)
		{
			const double Offset = TriangleIndex * 10.0;
			const int32 VertexA = Mesh->AppendVertex(InVertexOffset + FVector3d(Offset, 0.0, 0.0));
			const int32 VertexB = Mesh->AppendVertex(InVertexOffset + FVector3d(Offset + 1.0, 0.0, 0.0));
			const int32 VertexC = Mesh->AppendVertex(InVertexOffset + FVector3d(Offset, 1.0, 0.0));
			Mesh->AppendTriangle(VertexA, VertexB, VertexC);
		}

		return Mesh;
	}

	void SeedFoliage(FPVLODData& InOutLOD, const TConstArrayView<FVector3f> InPivots)
	{
		PV::Facades::FFoliageFacade Facade = InOutLOD.MakeFoliageFacade();
		for (int32 InstanceIndex = 0; InstanceIndex < InPivots.Num(); ++InstanceIndex)
		{
			PV::Facades::FFoliageEntryData Entry = {};
			Entry.NameId = 0;
			Entry.BranchId = 0;
			Entry.PivotPoint = InPivots[InstanceIndex];
			Entry.UpVector = FVector3f::UpVector;
			Entry.NormalVector = FVector3f::ForwardVector;
			Entry.Scale = 1.0f;
			Entry.InstanceID = InstanceIndex;

			Facade.AddFoliageEntry(Entry);
		}
	}

	void AttachBranchIds(FDynamicMesh3& InOutMesh, const int32 InBranchIdBase)
	{
		PV::TDynamicMeshVertexAttributeExt<int32>& BranchIds = PV::MeshVertexBranchIdsAttribute.GetOrAttachAttribute(InOutMesh);
		PV::TDynamicMeshVertexAttributeExt<int32>& BranchPointIds = PV::MeshVertexBranchPointIdsAttribute.GetOrAttachAttribute(InOutMesh);

		int32 Ordinal = 0;
		for (const int32 VertexID : InOutMesh.VertexIndicesItr())
		{
			BranchIds.SetValue(VertexID, InBranchIdBase + Ordinal % 3);
			BranchPointIds.SetValue(VertexID, Ordinal);
			++Ordinal;
		}
	}

	FPVLODData MakeLOD(const FLODSpec& InSpec)
	{
		FPVLODData LOD;
		LOD.Skeleton = MakeShared<FManagedArrayCollection>(MakeCollection(NumSkeletonPoints));
		LOD.Mesh = MakeMesh(InSpec.NumTriangles, InSpec.VertexOffset);
		LOD.MaterialPaths = InSpec.MaterialPaths;
		LOD.MeshedPoints = TBitArray<>(true, NumSkeletonPoints);

		if (LOD.MeshedPoints.IsValidIndex(InSpec.ClearedMaskBit))
		{
			LOD.MeshedPoints[InSpec.ClearedMaskBit] = false;
		}

		if (InSpec.BranchIdBase != INDEX_NONE)
		{
			AttachBranchIds(*LOD.Mesh, InSpec.BranchIdBase);
		}

		if (!InSpec.FoliagePivots.IsEmpty())
		{
			SeedFoliage(LOD, InSpec.FoliagePivots);
		}

		return LOD;
	}

	UPVMeshData* MakeChain(const TArray<FLODSpec>& InSpecs, const float InBaseCollectionOffset = 0.0f)
	{
		UPVMeshData* Chain = NewObject<UPVMeshData>();
		Chain->Initialize(MakeCollection(NumSkeletonPoints, InBaseCollectionOffset));

		TArray<FPVLODData> LODs;
		LODs.Reserve(InSpecs.Num());
		for (const FLODSpec& Spec : InSpecs)
		{
			LODs.Add(MakeLOD(Spec));
		}
		Chain->InitializeLODs(MoveTemp(LODs));

		return Chain;
	}

	uint32 ComputeFullCrc(const UPVData& InData)
	{
		FArchiveCrc32 Ar;
		InData.AddToCrc(Ar, /*bFullDataCrc=*/true);

		return Ar.GetCrc();
	}

	uint32 ComputeShallowCrc(const UPVData& InData)
	{
		FArchiveCrc32 Ar;
		InData.AddToCrc(Ar, /*bFullDataCrc=*/false);

		return Ar.GetCrc();
	}

	TArray<FLODSpec> MakeBaselineSpecs()
	{
		FLODSpec Fine;
		Fine.NumTriangles = 4;
		Fine.BranchIdBase = 0;

		FLODSpec Coarse;
		Coarse.NumTriangles = 2;
		Coarse.ClearedMaskBit = 5;
		Coarse.BranchIdBase = 0;

		return {Fine, Coarse};
	}
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInLODCountHashDifferently)
{
	using namespace PVMeshDataTests;

	const TArray<FLODSpec> Specs = MakeBaselineSpecs();

	const UPVMeshData* OneLOD = MakeChain({Specs[0]});
	const UPVMeshData* TwoLODs = MakeChain(Specs);
	UTEST_EQUAL("The short chain carries one LOD", OneLOD->NumLODs(), 1);
	UTEST_EQUAL("The long chain carries two", TwoLODs->NumLODs(), 2);

	UTEST_TRUE("The two chains share their LOD 0 material list", OneLOD->GetLOD(0).MaterialPaths == TwoLODs->GetLOD(0).MaterialPaths);
	UTEST_EQUAL("And their LOD 0 triangle count", OneLOD->GetLOD(0).Mesh->TriangleCount(), TwoLODs->GetLOD(0).Mesh->TriangleCount());

	UTEST_NOT_EQUAL("A chain of one LOD does not hash as a chain of two", ComputeFullCrc(*OneLOD), ComputeFullCrc(*TwoLODs));

	return true;
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInOneLODsVertexPositionsHashDifferently)
{
	using namespace PVMeshDataTests;

	TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* Original = MakeChain(Specs);

	Specs[1].VertexOffset = FVector3d(0.0, 0.0, 3.5);
	const UPVMeshData* Moved = MakeChain(Specs);

	UTEST_EQUAL("Both chains carry two LODs", Original->NumLODs(), Moved->NumLODs());

	const FPVLODData& OriginalLOD = Original->GetLOD(1);
	const FPVLODData& MovedLOD = Moved->GetLOD(1);

	UTEST_EQUAL("The two LOD 1 meshes carry the same triangle count", OriginalLOD.Mesh->TriangleCount(), MovedLOD.Mesh->TriangleCount());
	UTEST_EQUAL("And the same vertex count", OriginalLOD.Mesh->VertexCount(), MovedLOD.Mesh->VertexCount());
	UTEST_TRUE("And the same meshed point mask", OriginalLOD.MeshedPoints == MovedLOD.MeshedPoints);
	UTEST_TRUE("And the same material list", OriginalLOD.MaterialPaths == MovedLOD.MaterialPaths);

	const PV::TDynamicMeshVertexAttributeExt<int32>* OriginalIds = PV::MeshVertexBranchIdsAttribute.GetAttribute(*OriginalLOD.Mesh);
	const PV::TDynamicMeshVertexAttributeExt<int32>* MovedIds = PV::MeshVertexBranchIdsAttribute.GetAttribute(*MovedLOD.Mesh);
	UTEST_NOT_NULL("The original LOD 1 carries per-vertex branch ids", OriginalIds);
	UTEST_NOT_NULL("The moved LOD 1 carries per-vertex branch ids", MovedIds);

	int32 NumMovedVertices = 0;
	int32 NumDifferingIds = 0;
	for (const int32 VertexID : OriginalLOD.Mesh->VertexIndicesItr())
	{
		NumMovedVertices += OriginalLOD.Mesh->GetVertex(VertexID).Equals(MovedLOD.Mesh->GetVertex(VertexID)) ? 0 : 1;
		NumDifferingIds += OriginalIds->GetValue(VertexID) == MovedIds->GetValue(VertexID) ? 0 : 1;
	}
	UTEST_TRUE("Every vertex really did move", NumMovedVertices == OriginalLOD.Mesh->VertexCount());
	UTEST_EQUAL("And not one branch id changed with them", NumDifferingIds, 0);

	UTEST_NOT_EQUAL("A vertex position change reaches the chain's hash", ComputeFullCrc(*Original), ComputeFullCrc(*Moved));

	return true;
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInOneLODsFoliageHashDifferently)
{
	using namespace PVMeshDataTests;

	TArray<FLODSpec> Specs = MakeBaselineSpecs();
	Specs[0].FoliagePivots = {FVector3f(1.0f, 0.0f, 0.0f), FVector3f(2.0f, 0.0f, 0.0f)};

	const UPVMeshData* Original = MakeChain(Specs);

	Specs[0].FoliagePivots[1] = FVector3f(2.0f, 5.0f, 0.0f);
	const UPVMeshData* Moved = MakeChain(Specs);

	const FPVLODData& OriginalLOD = Original->GetLOD(0);
	const FPVLODData& MovedLOD = Moved->GetLOD(0);

	UTEST_EQUAL("The original LOD 0 carries the seeded foliage", OriginalLOD.NumFoliageInstances(), 2);
	UTEST_EQUAL("And so does the moved one", MovedLOD.NumFoliageInstances(), 2);

	UTEST_EQUAL("Their meshes carry the same triangle count", OriginalLOD.Mesh->TriangleCount(), MovedLOD.Mesh->TriangleCount());
	UTEST_TRUE("Their meshed point masks match", OriginalLOD.MeshedPoints == MovedLOD.MeshedPoints);
	UTEST_TRUE("Their material lists match", OriginalLOD.MaterialPaths == MovedLOD.MaterialPaths);
	UTEST_FALSE("But their skeletons do not", OriginalLOD.GetSkeletonCollection() == MovedLOD.GetSkeletonCollection());

	UTEST_NOT_EQUAL("A foliage placement change reaches the chain's hash", ComputeFullCrc(*Original), ComputeFullCrc(*Moved));

	return true;
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInTheirBaseCollectionHashDifferently)
{
	using namespace PVMeshDataTests;

	const TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* Original = MakeChain(Specs);
	const UPVMeshData* Moved = MakeChain(Specs, /*InBaseCollectionOffset=*/7.0f);

	UTEST_EQUAL("Both chains carry the same LODs", Original->NumLODs(), Moved->NumLODs());
	for (int32 LODIndex = 0; LODIndex < Original->NumLODs(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);
		UTEST_TRUE(What + TEXT(" skeletons match"),
			Original->GetLOD(LODIndex).GetSkeletonCollection() == Moved->GetLOD(LODIndex).GetSkeletonCollection());
		UTEST_EQUAL(What + TEXT(" triangle counts match"),
			Original->GetLOD(LODIndex).Mesh->TriangleCount(), Moved->GetLOD(LODIndex).Mesh->TriangleCount());
	}

	UTEST_FALSE("Only the base collections differ", Original->GetCollection() == Moved->GetCollection());
	UTEST_NOT_EQUAL("A base collection change reaches the chain's hash", ComputeFullCrc(*Original), ComputeFullCrc(*Moved));

	return true;
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInMeshedPointsHashDifferently)
{
	using namespace PVMeshDataTests;

	TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* Original = MakeChain(Specs);

	Specs[1].ClearedMaskBit = 4;
	const UPVMeshData* Changed = MakeChain(Specs);

	UTEST_EQUAL("Both LOD 1 masks are the same length",
		Original->GetLOD(1).MeshedPoints.Num(), Changed->GetLOD(1).MeshedPoints.Num());
	UTEST_TRUE("Both LOD 1 masks drop the same number of points",
		Original->GetLOD(1).MeshedPoints.CountSetBits() == Changed->GetLOD(1).MeshedPoints.CountSetBits());
	UTEST_FALSE("But they drop different points", Original->GetLOD(1).MeshedPoints == Changed->GetLOD(1).MeshedPoints);
	UTEST_EQUAL("Their meshes carry the same triangle count",
		Original->GetLOD(1).Mesh->TriangleCount(), Changed->GetLOD(1).Mesh->TriangleCount());

	UTEST_NOT_EQUAL("A meshed point mask change reaches the chain's hash", ComputeFullCrc(*Original), ComputeFullCrc(*Changed));

	return true;
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInAMaterialPathHashDifferently)
{
	using namespace PVMeshDataTests;

	UTEST_NOT_EQUAL("The two material paths are different assets", GetBarkPath(), GetLeafPath());

	TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* Original = MakeChain(Specs);

	Specs[1].MaterialPaths = {GetLeafPath()};
	const UPVMeshData* Changed = MakeChain(Specs);

	UTEST_EQUAL("Both LOD 1 material lists are the same length",
		Original->GetLOD(1).MaterialPaths.Num(), Changed->GetLOD(1).MaterialPaths.Num());
	UTEST_FALSE("But they name different materials", Original->GetLOD(1).MaterialPaths == Changed->GetLOD(1).MaterialPaths);

	UTEST_NOT_EQUAL("A material path change reaches the chain's hash", ComputeFullCrc(*Original), ComputeFullCrc(*Changed));

	return true;
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInPerVertexBranchIdsHashDifferently)
{
	using namespace PVMeshDataTests;

	TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* Original = MakeChain(Specs);

	Specs[0].BranchIdBase = 7;
	const UPVMeshData* Rebranded = MakeChain(Specs);

	const PV::TDynamicMeshVertexAttributeExt<int32>* OriginalIds =
		PV::MeshVertexBranchIdsAttribute.GetAttribute(*Original->GetLOD(0).Mesh);
	const PV::TDynamicMeshVertexAttributeExt<int32>* RebrandedIds =
		PV::MeshVertexBranchIdsAttribute.GetAttribute(*Rebranded->GetLOD(0).Mesh);
	UTEST_NOT_NULL("The original LOD 0 carries per-vertex branch ids", OriginalIds);
	UTEST_NOT_NULL("The rebranded LOD 0 carries per-vertex branch ids", RebrandedIds);

	UTEST_EQUAL("The two meshes carry the same vertex count",
		Original->GetLOD(0).Mesh->VertexCount(), Rebranded->GetLOD(0).Mesh->VertexCount());

	int32 NumDifferingVertices = 0;
	for (const int32 VertexID : Original->GetLOD(0).Mesh->VertexIndicesItr())
	{
		NumDifferingVertices += OriginalIds->GetValue(VertexID) == RebrandedIds->GetValue(VertexID) ? 0 : 1;
	}
	UTEST_TRUE("The two meshes really do disagree about their branch ids", NumDifferingVertices > 0);

	UTEST_NOT_EQUAL("A per-vertex branch id change reaches the chain's hash",
		ComputeFullCrc(*Original), ComputeFullCrc(*Rebranded));

	return true;
}

PV_MESH_DATA_TEST(ChainsDifferingOnlyInWhetherTheyCarryBranchIdsHashDifferently)
{
	using namespace PVMeshDataTests;

	TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* Labelled = MakeChain(Specs);

	Specs[0].BranchIdBase = INDEX_NONE;
	const UPVMeshData* Unattached = MakeChain(Specs);

	UTEST_NOT_NULL("The labelled LOD 0 carries per-vertex branch ids",
		PV::MeshVertexBranchIdsAttribute.GetAttribute(*Labelled->GetLOD(0).Mesh));
	UTEST_NULL("The unattached LOD 0 carries none",
		PV::MeshVertexBranchIdsAttribute.GetAttribute(*Unattached->GetLOD(0).Mesh));
	UTEST_EQUAL("The two meshes carry the same vertex count",
		Labelled->GetLOD(0).Mesh->VertexCount(), Unattached->GetLOD(0).Mesh->VertexCount());

	UTEST_NOT_EQUAL("Losing the per-vertex branch ids reaches the chain's hash",
		ComputeFullCrc(*Labelled), ComputeFullCrc(*Unattached));

	return true;
}

PV_MESH_DATA_TEST(TheFullDataCrcIsDeterministicAndContentAddressed)
{
	using namespace PVMeshDataTests;

	const TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* First = MakeChain(Specs);
	const UPVMeshData* Second = MakeChain(Specs);

	UTEST_EQUAL("Hashing one chain twice gives the same value", ComputeFullCrc(*First), ComputeFullCrc(*First));
	UTEST_EQUAL("Two chains built from the same description hash the same", ComputeFullCrc(*First), ComputeFullCrc(*Second));

	UTEST_EQUAL("The graph cache agrees that the two chains are the same data",
		First->GetOrComputeCrc(/*bFullDataCrc=*/true).GetValue(), Second->GetOrComputeCrc(/*bFullDataCrc=*/true).GetValue());

	return true;
}

PV_MESH_DATA_TEST(TheShallowCrcNamesTheObjectRatherThanItsContents)
{
	using namespace PVMeshDataTests;

	const TArray<FLODSpec> Specs = MakeBaselineSpecs();
	const UPVMeshData* First = MakeChain(Specs);
	const UPVMeshData* Second = MakeChain(Specs);

	UTEST_EQUAL("The shallow hash of one chain is stable", ComputeShallowCrc(*First), ComputeShallowCrc(*First));
	UTEST_NOT_EQUAL("Two chains with the same contents still hash apart without a full data crc",
		ComputeShallowCrc(*First), ComputeShallowCrc(*Second));
	UTEST_EQUAL("While their full data hashes match", ComputeFullCrc(*First), ComputeFullCrc(*Second));

	return true;
}

PV_MESH_DATA_TEST(TwoSubclassesWithEqualCollectionsHashDifferently)
{
	using namespace PVMeshDataTests;

	UPVGrowthData* Growth = NewObject<UPVGrowthData>();
	UPVFoliageData* Foliage = NewObject<UPVFoliageData>();
	Growth->Initialize(MakeCollection(NumSkeletonPoints));
	Foliage->Initialize(MakeCollection(NumSkeletonPoints));

	UTEST_TRUE("The two objects carry equal collections", Growth->GetCollection() == Foliage->GetCollection());
	UTEST_NOT_EQUAL("Two PV data subclasses holding the same collection hash apart",
		ComputeFullCrc(*Growth), ComputeFullCrc(*Foliage));

	return true;
}

PV_MESH_DATA_TEST(DuplicationKeepsTheSubclassItsLODsAndItsPayload)
{
	using namespace PVMeshDataTests;

	UPVMeshData* Source = MakeChain(MakeBaselineSpecs());

	const UMaterial* Resource = UMaterial::GetDefaultMaterial(MD_Surface);
	UTEST_NOT_NULL("A managed resource to carry across", Resource);
	Source->AddManagedResource(Resource);

#if WITH_EDITORONLY_DATA
	FPVDebugSettings DebugSettings;
	DebugSettings.VisualizationSettings.AddDefaulted_GetRef().AttributeToFilter = "PVMeshDataTestsAttribute";
	Source->SetDebugSettings(DebugSettings);
#endif

	UPCGSpatialData* Duplicate = Source->DuplicateData(/*Context=*/nullptr);
	UTEST_NOT_NULL("The chain duplicated", Duplicate);

	UTEST_TRUE("The duplicate is still a mesh data", Duplicate->IsA<UPVMeshData>());
	UTEST_EQUAL("And nothing but a mesh data", Duplicate->GetClass(), UPVMeshData::StaticClass());

	const UPVMeshData* DuplicateChain = CastChecked<UPVMeshData>(Duplicate);
	UTEST_EQUAL("The duplicate carries the whole chain", DuplicateChain->NumLODs(), Source->NumLODs());

	for (int32 LODIndex = 0; LODIndex < Source->NumLODs(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("Duplicated LOD %d"), LODIndex);
		const FPVLODData& DuplicatedLOD = DuplicateChain->GetLOD(LODIndex);
		const FPVLODData& SourceLOD = Source->GetLOD(LODIndex);

		UTEST_TRUE(What + TEXT(" carries a skeleton and a mesh"), DuplicatedLOD.IsValid());
		UTEST_EQUAL(What + TEXT(" triangle count"), DuplicatedLOD.Mesh->TriangleCount(), SourceLOD.Mesh->TriangleCount());
		UTEST_TRUE(What + TEXT(" meshed point mask"), DuplicatedLOD.MeshedPoints == SourceLOD.MeshedPoints);
		UTEST_TRUE(What + TEXT(" material list"), DuplicatedLOD.MaterialPaths == SourceLOD.MaterialPaths);
	}

	UTEST_EQUAL("The duplicate keeps the managed resources alive",
		DuplicateChain->GetManagedResources().Num(), Source->GetManagedResources().Num());
	UTEST_TRUE("Including the one that was added", DuplicateChain->GetManagedResources().Contains(Resource));

#if WITH_EDITORONLY_DATA
	const FPVDebugSettings DuplicatedDebugSettings = DuplicateChain->GetDebugSettings();
	UTEST_EQUAL("The duplicate keeps the debug settings", DuplicatedDebugSettings.VisualizationSettings.Num(), 1);
	UTEST_EQUAL("Including what they filter on",
		DuplicatedDebugSettings.VisualizationSettings[0].AttributeToFilter.ToString(), FString(TEXT("PVMeshDataTestsAttribute")));
#endif

	return true;
}

PV_MESH_DATA_TEST(DuplicationDeepCopiesTheCollectionAndSharesTheLODPayload)
{
	using namespace PVMeshDataTests;

	UPVMeshData* Source = MakeChain(MakeBaselineSpecs());

	UPVMeshData* Duplicate = CastChecked<UPVMeshData>(Source->DuplicateData(/*Context=*/nullptr));
	UTEST_EQUAL("The duplicate carries the whole chain", Duplicate->NumLODs(), Source->NumLODs());

	UTEST_NOT_EQUAL("The duplicated collection is its own object", &Duplicate->GetCollection(), &Source->GetCollection());
	UTEST_TRUE("With the same contents", Duplicate->GetCollection() == Source->GetCollection());

	UTEST_EQUAL("The duplicated LOD 0 shares its skeleton with the source",
		Duplicate->GetLOD(0).Skeleton.Get(), Source->GetLOD(0).Skeleton.Get());
	UTEST_EQUAL("And its mesh", Duplicate->GetLOD(0).Mesh.Get(), Source->GetLOD(0).Mesh.Get());
	UTEST_TRUE("Which the LOD reports as shared", Duplicate->GetLOD(0).IsSkeletonShared());

	const int32 SourcePointCount = Source->GetLOD(0).GetSkeletonCollection().NumElements(PV::GroupNames::PointGroup);
	UTEST_TRUE("Source LOD 0 carries points", SourcePointCount > 0);

	FPVLODData& UnsharedLOD = Duplicate->GetMutableLOD(0);
	UTEST_NOT_EQUAL("The mutable accessor hands out a private skeleton", UnsharedLOD.Skeleton.Get(), Source->GetLOD(0).Skeleton.Get());
	UTEST_NOT_EQUAL("And a private mesh", UnsharedLOD.Mesh.Get(), Source->GetLOD(0).Mesh.Get());

	UnsharedLOD.Skeleton->AddElements(1, PV::GroupNames::PointGroup);
	UTEST_EQUAL("Writing to the duplicate leaves the source alone",
		Source->GetLOD(0).GetSkeletonCollection().NumElements(PV::GroupNames::PointGroup), SourcePointCount);

	return true;
}

#undef PV_MESH_DATA_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
