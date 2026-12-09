// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "BoneWeights.h"
#include "DynamicWindImportData.h"
#include "MaterialDomain.h"
#include "SkeletalMeshAttributes.h"

#include "DataTypes/PVLODData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"

#include "Exporter/PVExportHelper.h"
#include "Exporter/PVMeshExporter.h"

#include "Facades/PVBoneFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVMeshBuffer.h"

#include "Materials/Material.h"

#include "Tests/PVLODTestFixtures.h"
#include "Tests/PVTestsCommon.h"

#define PV_EXPORT_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(Export, TestName)

namespace PVExportTests
{
	// Three materials that always load, since ResolveMaterialSlots replaces anything it cannot.
	const FSoftObjectPath BarkPath(TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial"));
	const FSoftObjectPath LeafPath(TEXT("/Engine/EngineMaterials/DefaultDecalMaterial.DefaultDecalMaterial"));
	const FSoftObjectPath MossPath(TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));

	constexpr int32 NumTestBones = 4;

	using EMeshSkinWeightsResult = PV::Export::Internal::EMeshSkinWeightsResult;

	static FSoftObjectPath GetDefaultMaterialPath()
	{
		return FSoftObjectPath(UMaterial::GetDefaultMaterial(MD_Surface));
	}

	static UObject* TryLoadQuietly(const FSoftObjectPath& InPath)
	{
		return InPath.TryLoad(nullptr, static_cast<ELoadFlags>(LOAD_NoWarn | LOAD_Quiet));
	}

	static TSharedRef<UE::Geometry::FDynamicMesh3> MakeMeshWithMaterialIDs(const int32 InNumMaterialIDs)
	{
		const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeShared<UE::Geometry::FDynamicMesh3>();
		Mesh->EnableAttributes();

		TArray<int32> TriangleIDs;
		TriangleIDs.Reserve(InNumMaterialIDs);
		for (int32 MaterialID = 0; MaterialID < InNumMaterialIDs; ++MaterialID)
		{
			const double Offset = MaterialID * 10.0;
			const int32 VertexA = Mesh->AppendVertex(FVector3d(Offset, 0.0, 0.0));
			const int32 VertexB = Mesh->AppendVertex(FVector3d(Offset + 1.0, 0.0, 0.0));
			const int32 VertexC = Mesh->AppendVertex(FVector3d(Offset, 1.0, 0.0));
			TriangleIDs.Add(Mesh->AppendTriangle(VertexA, VertexB, VertexC));
		}

		Mesh->Attributes()->EnableMaterialID();
		for (int32 MaterialID = 0; MaterialID < TriangleIDs.Num(); ++MaterialID)
		{
			Mesh->Attributes()->GetMaterialID()->SetValue(TriangleIDs[MaterialID], MaterialID);
		}

		return Mesh;
	}

	static FPVLODData MakeLOD(TArray<FSoftObjectPath>&& InMaterialPaths)
	{
		FPVLODData LOD;
		LOD.Skeleton = MakeShared<FManagedArrayCollection>();
		LOD.Mesh = MakeMeshWithMaterialIDs(InMaterialPaths.Num());
		LOD.MaterialPaths = MoveTemp(InMaterialPaths);

		return LOD;
	}

	static TArray<int32> ResolveSectionToSlot(const PV::Export::FPVExportSource& InSource, const int32 InLODIndex)
	{
		const TArray<FSoftObjectPath>& MaterialPaths = InSource.LODs[InLODIndex].MaterialPaths;

		TArray<int32> SectionToSlot;
		SectionToSlot.Reserve(MaterialPaths.Num());
		for (const FSoftObjectPath& MaterialPath : MaterialPaths)
		{
			SectionToSlot.Add(InSource.MaterialSlots.IndexOfByKey(MaterialPath));
		}

		return SectionToSlot;
	}

	static UE::AnimationCore::FBoneWeights MakeVertexWeights(const int32 InVertexID)
	{
		const UE::AnimationCore::FBoneWeight Influences[] = {
			UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(InVertexID % NumTestBones), 0.75f),
			UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>((InVertexID + 1) % NumTestBones), 0.25f)
		};

		return UE::AnimationCore::FBoneWeights::Create(Influences);
	}

	static bool VertexWeightsNameBoneOutside(const int32 InVertexID, const int32 InNumBones)
	{
		const UE::AnimationCore::FBoneWeights Weights = MakeVertexWeights(InVertexID);
		for (int32 WeightIndex = 0; WeightIndex < Weights.Num(); ++WeightIndex)
		{
			if (Weights[WeightIndex].GetBoneIndex() >= InNumBones)
			{
				return true;
			}
		}

		return false;
	}

	static int32 CountVerticesNamingBoneOutside(const UE::Geometry::FDynamicMesh3& InMesh, const int32 InNumBones)
	{
		int32 NumOutside = 0;
		for (const int32 VertexID : InMesh.VertexIndicesItr())
		{
			NumOutside += VertexWeightsNameBoneOutside(VertexID, InNumBones) ? 1 : 0;
		}

		return NumOutside;
	}

	static TSharedRef<UE::Geometry::FDynamicMesh3> MakeSkinnedMesh(const bool bInSparse)
	{
		constexpr int32 NumTriangles = 3;

		const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeShared<UE::Geometry::FDynamicMesh3>();
		Mesh->EnableAttributes();

		for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
		{
			const double Offset = TriangleIndex * 10.0;
			const int32 VertexA = Mesh->AppendVertex(FVector3d(Offset, 0.0, 0.0));
			const int32 VertexB = Mesh->AppendVertex(FVector3d(Offset + 1.0, 0.0, 0.0));
			const int32 VertexC = Mesh->AppendVertex(FVector3d(Offset, 1.0, 0.0));
			Mesh->AppendTriangle(VertexA, VertexB, VertexC);
		}

		if (bInSparse)
		{
			Mesh->RemoveTriangle(1, /*bRemoveIsolatedVertices=*/false);
			Mesh->RemoveVertex(4);
		}

		UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* const SkinWeights =
			new UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute(&Mesh.Get());
		Mesh->Attributes()->AttachSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName, SkinWeights);

		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			SkinWeights->SetValue(VertexID, MakeVertexWeights(VertexID));
		}

		return Mesh;
	}

	static TSharedRef<UE::Geometry::FDynamicMesh3> MakeSkinnedMeshWithUnresolvedVertices(int32& OutNumUnresolved)
	{
		const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeSkinnedMesh(/*bInSparse=*/false);
		UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* const SkinWeights =
			Mesh->Attributes()->GetSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName);

		OutNumUnresolved = 0;
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			if (VertexID % 2 == 0)
			{
				SkinWeights->SetValue(VertexID, UE::AnimationCore::FBoneWeights());
				++OutNumUnresolved;
			}
		}

		return Mesh;
	}

	static TArray<int32> GetVertexIterationOrder(const UE::Geometry::FDynamicMesh3& InMesh)
	{
		TArray<int32> VertexIDs;
		VertexIDs.Reserve(InMesh.VertexCount());
		for (const int32 VertexID : InMesh.VertexIndicesItr())
		{
			VertexIDs.Add(VertexID);
		}

		return VertexIDs;
	}

	static void AppendUnskinned(const UE::Geometry::FDynamicMesh3& InMesh, PV::Export::FPVMeshBuffer& OutBuffer)
	{
		OutBuffer.SetNumBones(NumTestBones);

		PV::Export::FAppendFromMeshOptions Options;
		Options.bCopyBones = false;
		Options.bCreateDefaultBoneHierarchy = false;
		Options.BoneParentCopyBehavior = PV::Export::EBoneParentCopyBehavior::CreateRootBones;
		Options.SetMaterials({GetDefaultMaterialPath()});

		OutBuffer.AppendFromDynamicMesh(InMesh, Options);
	}

	static void CheckBufferWeights(
		FAutomationTestBase& InTest,
		const PV::Export::FPVMeshBuffer& InBuffer,
		const int32 InVertexOffset,
		const TConstArrayView<int32> InVertexIterationOrder,
		const FString& InWhat,
		const int32 InNumBones = NumTestBones
	)
	{
		for (int32 Ordinal = 0; Ordinal < InVertexIterationOrder.Num(); ++Ordinal)
		{
			const FString What = FString::Printf(TEXT("%s buffer vertex %d"), *InWhat, InVertexOffset + Ordinal);
			const PV::Export::FPVMeshVertex& Vertex = InBuffer.GetVertices()[InVertexOffset + Ordinal];

			if (VertexWeightsNameBoneOutside(InVertexIterationOrder[Ordinal], InNumBones))
			{
				InTest.TestEqual(What + TEXT(" is left unskinned"), Vertex.NumWeights, 0);
				continue;
			}

			const UE::AnimationCore::FBoneWeights Expected = MakeVertexWeights(InVertexIterationOrder[Ordinal]);

			InTest.TestEqual(What + TEXT(" influence count"), Vertex.NumWeights, Expected.Num());
			if (Vertex.NumWeights != Expected.Num())
			{
				continue;
			}

			for (int32 WeightIndex = 0; WeightIndex < Expected.Num(); ++WeightIndex)
			{
				InTest.TestEqual(
					FString::Printf(TEXT("%s influence %d bone"), *What, WeightIndex),
					static_cast<int32>(Vertex.Weights[WeightIndex].GetBoneIndex()),
					static_cast<int32>(Expected[WeightIndex].GetBoneIndex())
				);
				InTest.TestNearlyEqual(
					FString::Printf(TEXT("%s influence %d weight"), *What, WeightIndex),
					Vertex.Weights[WeightIndex].GetWeight(),
					Expected[WeightIndex].GetWeight()
				);
			}
		}
	}
}

PV_EXPORT_TEST(MaterialSlotsAlwaysCoverSlotZero)
{
	using namespace PVExportTests;

	const TArray<FSoftObjectPath> Slots = PV::Export::Internal::ResolveMaterialSlots({}, INDEX_NONE);
	UTEST_EQUAL("An empty material list still resolves one slot", Slots.Num(), 1);
	UTEST_EQUAL("The padded slot is the engine default material", Slots[0], GetDefaultMaterialPath());

	return true;
}

PV_EXPORT_TEST(MaterialSlotsSubstituteTheDefaultForWhatWillNotLoad)
{
	using namespace PVExportTests;

	const FSoftObjectPath MissingPath(TEXT("/Game/PVExportTests/NoSuchMaterial.NoSuchMaterial"));
	const UObject* const Missing = TryLoadQuietly(MissingPath);
	UTEST_NULL("The unresolvable path really does not resolve", Missing);

	const TArray<FSoftObjectPath> AuthoredPaths = {BarkPath, MissingPath};
	const TArray<FSoftObjectPath> Slots = PV::Export::Internal::ResolveMaterialSlots(AuthoredPaths, 1);
	UTEST_EQUAL("Both authored slots survive", Slots.Num(), 2);
	UTEST_EQUAL("The loadable path is kept verbatim", Slots[0], BarkPath);
	UTEST_EQUAL("The unloadable path becomes the engine default", Slots[1], GetDefaultMaterialPath());

	return true;
}

PV_EXPORT_TEST(DivergentPerLODMaterialListsUnionLODZeroFirst)
{
	using namespace PVExportTests;

	const TArray<FSoftObjectPath> UniqueMaterialPaths = {BarkPath, LeafPath, MossPath};
	for (const FSoftObjectPath& MaterialPath : UniqueMaterialPaths)
	{
		UObject* const Material = TryLoadQuietly(MaterialPath);
		UTEST_NOT_NULL(*FString::Printf(TEXT("%s loads"), *MaterialPath.ToString()), Material);
		UTEST_NOT_EQUAL("An authored material is not the default substitute", MaterialPath, GetDefaultMaterialPath());
	}
	UTEST_NOT_EQUAL("Bark and Leaf are different materials", BarkPath, LeafPath);
	UTEST_NOT_EQUAL("Leaf and Moss are different materials", LeafPath, MossPath);
	UTEST_NOT_EQUAL("Bark and Moss are different materials", BarkPath, MossPath);

	TArray<FPVLODData> LODs;
	LODs.Add(MakeLOD({BarkPath, LeafPath}));
	LODs.Add(MakeLOD({LeafPath}));
	LODs.Add(MakeLOD({LeafPath, BarkPath, MossPath}));

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		UTEST_EQUAL(*FString::Printf(TEXT("LOD %d meshes one triangle per material id"), LODIndex),
			LODs[LODIndex].Mesh->TriangleCount(), LODs[LODIndex].MaterialPaths.Num());
		UTEST_EQUAL(*FString::Printf(TEXT("LOD %d mesh carries its highest material id"), LODIndex),
			PV::Export::Internal::GetMaxMaterialID(*LODs[LODIndex].Mesh), LODs[LODIndex].MaterialPaths.Num() - 1);
	}

	const FManagedArrayCollection OriginalSkeleton;
	PV::Export::FPVExportSource Source;
	UTEST_TRUE("The chain resolves into an export source", PV::Export::BuildExportSource(OriginalSkeleton, LODs, /*bInMergesFoliageGeometry=*/true, Source));

	UTEST_EQUAL("The source carries the whole chain", Source.NumLODs(), LODs.Num());
	UTEST_TRUE("The source points at the skeleton it was given", Source.OriginalSkeleton == &OriginalSkeleton);

	const TArray<FSoftObjectPath> ExpectedSlots = {BarkPath, LeafPath, MossPath};
	UTEST_TRUE("The union is LOD 0 seeded, deduped and in first-seen order", Source.MaterialSlots == ExpectedSlots);

	const TArray<TArray<int32>> ExpectedSectionToSlot = {
		{0, 1},
		{1},
		{1, 0, 2}
	};

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		UTEST_TRUE(What + TEXT(" keeps its own material list verbatim"),
			Source.LODs[LODIndex].MaterialPaths == LODs[LODIndex].MaterialPaths);
		UTEST_TRUE(What + TEXT(" points at the LOD it was built from"), Source.LODs[LODIndex].LODData == &LODs[LODIndex]);
		UTEST_TRUE(What + TEXT(" material ids remap onto the union"),
			ResolveSectionToSlot(Source, LODIndex) == ExpectedSectionToSlot[LODIndex]);
	}

	return true;
}

PV_EXPORT_TEST(ASingleLODChainKeepsItsOwnSlotOrder)
{
	using namespace PVExportTests;

	TArray<FPVLODData> LODs;
	LODs.Add(MakeLOD({MossPath, BarkPath, LeafPath}));

	const FManagedArrayCollection OriginalSkeleton;
	PV::Export::FPVExportSource Source;
	UTEST_TRUE("The chain resolves into an export source", PV::Export::BuildExportSource(OriginalSkeleton, LODs, /*bInMergesFoliageGeometry=*/true, Source));

	UTEST_TRUE("The union is the single LOD's list", Source.MaterialSlots == LODs[0].MaterialPaths);
	UTEST_TRUE("Its material ids are unchanged", ResolveSectionToSlot(Source, 0) == TArray<int32>({0, 1, 2}));

	return true;
}

PV_EXPORT_TEST(AnInvalidLODRejectsTheWholeChain)
{
	using namespace PVExportTests;

	AddExpectedErrorPlain(TEXT("Cannot export LOD 1"));

	TArray<FPVLODData> LODs;
	LODs.Add(MakeLOD({BarkPath}));
	LODs.Add(MakeLOD({LeafPath}));
	LODs[1].Mesh.Reset();

	UTEST_TRUE("The surviving LOD is valid", LODs[0].IsValid());
	UTEST_FALSE("The broken LOD is not", LODs[1].IsValid());

	PV::Export::FPVExportSource Source;
	Source.MaterialSlots.Add(MossPath);

	const FManagedArrayCollection OriginalSkeleton;
	UTEST_FALSE("A chain with an invalid LOD is rejected", PV::Export::BuildExportSource(OriginalSkeleton, LODs, /*bInMergesFoliageGeometry=*/true, Source));

	UTEST_TRUE("The rejected chain left the caller's source untouched", Source.LODs.IsEmpty());
	UTEST_TRUE("Including its material union", Source.MaterialSlots == TArray<FSoftObjectPath>({MossPath}));
	UTEST_TRUE("And its skeleton", Source.OriginalSkeleton == nullptr);

	return true;
}

PV_EXPORT_TEST(SkinWeightsLandOnTheBufferVerticesTheirMeshWasAppendedInto)
{
	using namespace PVExportTests;

	UTEST_NOT_EQUAL("Neighbouring vertices expect different bones",
		static_cast<int32>(MakeVertexWeights(0)[0].GetBoneIndex()),
		static_cast<int32>(MakeVertexWeights(1)[0].GetBoneIndex()));

	const TArray<bool> SparseCases = {false, true};
	for (const bool bSparse : SparseCases)
	{
		const FString What = bSparse ? TEXT("Sparse mesh") : TEXT("Compact mesh");

		const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeSkinnedMesh(bSparse);
		const TArray<int32> VertexIterationOrder = GetVertexIterationOrder(*Mesh);

		UTEST_TRUE(What + TEXT(" compactness is the case under test"), Mesh->IsCompactV() == !bSparse);
		UTEST_TRUE(What + TEXT(" carries vertices"), Mesh->VertexCount() > 0);
		UTEST_EQUAL(What + TEXT(" iteration order covers every vertex"), VertexIterationOrder.Num(), Mesh->VertexCount());

		const bool bLastVertexIDIsDisplaced = VertexIterationOrder.Last() != VertexIterationOrder.Num() - 1;
		UTEST_TRUE(What + TEXT(" has a vertex the compact derivation would misplace"), bLastVertexIDIsDisplaced == bSparse);

		PV::Export::FPVMeshBuffer Buffer;
		AppendUnskinned(*Mesh, Buffer);

		UTEST_EQUAL(What + TEXT(" fills one buffer vertex per mesh vertex"), Buffer.NumVertices(), Mesh->VertexCount());

		for (int32 BufferIndex = 0; BufferIndex < Buffer.NumVertices(); ++BufferIndex)
		{
			UTEST_EQUAL(*FString::Printf(TEXT("%s buffer vertex %d arrives unskinned"), *What, BufferIndex),
				Buffer.GetVertices()[BufferIndex].NumWeights, 0);
		}

		int32 NumUnskinnedVertices = INDEX_NONE;
		UTEST_TRUE(What + TEXT(" is skinned"),
			PV::Export::Internal::ApplyMeshSkinWeights(*Mesh, 0, NumTestBones, Buffer, NumUnskinnedVertices)
				== EMeshSkinWeightsResult::Applied);
		UTEST_EQUAL(What + TEXT(" leaves no vertex unskinned"), NumUnskinnedVertices, 0);

		CheckBufferWeights(*this, Buffer, 0, VertexIterationOrder, What);
	}

	return true;
}

PV_EXPORT_TEST(SkinWeightsAreAppliedAtTheOffsetTheirMeshLandedAt)
{
	using namespace PVExportTests;

	const TSharedRef<UE::Geometry::FDynamicMesh3> First = MakeSkinnedMesh(/*bInSparse=*/false);
	const TSharedRef<UE::Geometry::FDynamicMesh3> Second = MakeSkinnedMesh(/*bInSparse=*/true);

	PV::Export::FPVMeshBuffer Buffer;
	AppendUnskinned(*First, Buffer);

	const int32 SecondOffset = Buffer.NumVertices();
	UTEST_TRUE("The first mesh occupies the front of the buffer", SecondOffset > 0);

	AppendUnskinned(*Second, Buffer);
	UTEST_EQUAL("Both meshes are in the buffer", Buffer.NumVertices(), SecondOffset + Second->VertexCount());

	int32 NumUnskinnedVertices = INDEX_NONE;
	UTEST_TRUE("The first mesh is skinned",
		PV::Export::Internal::ApplyMeshSkinWeights(*First, 0, NumTestBones, Buffer, NumUnskinnedVertices)
			== EMeshSkinWeightsResult::Applied);
	UTEST_TRUE("The second mesh is skinned",
		PV::Export::Internal::ApplyMeshSkinWeights(*Second, SecondOffset, NumTestBones, Buffer, NumUnskinnedVertices)
			== EMeshSkinWeightsResult::Applied);

	CheckBufferWeights(*this, Buffer, 0, GetVertexIterationOrder(*First), TEXT("First mesh"));
	CheckBufferWeights(*this, Buffer, SecondOffset, GetVertexIterationOrder(*Second), TEXT("Second mesh"));

	return true;
}

PV_EXPORT_TEST(WeightsNamingABoneOutsideTheSkeletonAreRejected)
{
	using namespace PVExportTests;

	const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeSkinnedMesh(/*bInSparse=*/false);

	PV::Export::FPVMeshBuffer Buffer;
	AppendUnskinned(*Mesh, Buffer);

	int32 NumUnskinnedVertices = INDEX_NONE;
	UTEST_TRUE("A weight outside the reference skeleton is rejected",
		PV::Export::Internal::ApplyMeshSkinWeights(*Mesh, 0, NumTestBones - 1, Buffer, NumUnskinnedVertices)
			== EMeshSkinWeightsResult::PartiallyApplied);
	UTEST_EQUAL("Every vertex naming the missing bone is counted",
		NumUnskinnedVertices, CountVerticesNamingBoneOutside(*Mesh, NumTestBones - 1));

	UTEST_TRUE("The same mesh against the full skeleton is accepted",
		PV::Export::Internal::ApplyMeshSkinWeights(*Mesh, 0, NumTestBones, Buffer, NumUnskinnedVertices)
			== EMeshSkinWeightsResult::Applied);
	UTEST_EQUAL("Which leaves nothing unskinned", NumUnskinnedVertices, 0);

	return true;
}

PV_EXPORT_TEST(AMeshWithNoSkinWeightsIsReportedRatherThanSkinned)
{
	using namespace PVExportTests;

	const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeMeshWithMaterialIDs(1);
	UTEST_TRUE("The mesh carries vertices to skin", Mesh->VertexCount() > 0);

	PV::Export::FPVMeshBuffer Buffer;
	AppendUnskinned(*Mesh, Buffer);

	int32 NumUnskinnedVertices = INDEX_NONE;
	UTEST_TRUE("A mesh with no skin weight attribute reports its weights missing",
		PV::Export::Internal::ApplyMeshSkinWeights(*Mesh, 0, NumTestBones, Buffer, NumUnskinnedVertices)
			== EMeshSkinWeightsResult::Missing);
	UTEST_EQUAL("A missing attribute counts no skipped vertices", NumUnskinnedVertices, 0);

	for (int32 BufferIndex = 0; BufferIndex < Buffer.NumVertices(); ++BufferIndex)
	{
		UTEST_EQUAL(*FString::Printf(TEXT("Buffer vertex %d is left unskinned"), BufferIndex),
			Buffer.GetVertices()[BufferIndex].NumWeights, 0);
	}

	return true;
}

PV_EXPORT_TEST(AMeshOnlySomeOfWhoseWeightsAreOutOfRangeIsPartiallySkinned)
{
	using namespace PVExportTests;

	constexpr int32 NumBones = NumTestBones - 1;

	const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeSkinnedMesh(/*bInSparse=*/false);
	const TArray<int32> VertexIterationOrder = GetVertexIterationOrder(*Mesh);

	const int32 NumExpectedUnskinned = CountVerticesNamingBoneOutside(*Mesh, NumBones);
	UTEST_TRUE("Some vertices name the dropped bone", NumExpectedUnskinned > 0);
	UTEST_TRUE("And some do not", NumExpectedUnskinned < Mesh->VertexCount());

	PV::Export::FPVMeshBuffer Buffer;
	AppendUnskinned(*Mesh, Buffer);

	int32 NumUnskinnedVertices = INDEX_NONE;
	UTEST_TRUE("A mesh some of whose vertices name the dropped bone is partially skinned",
		PV::Export::Internal::ApplyMeshSkinWeights(*Mesh, 0, NumBones, Buffer, NumUnskinnedVertices)
			== EMeshSkinWeightsResult::PartiallyApplied);
	UTEST_EQUAL("Exactly the vertices naming the dropped bone are counted", NumUnskinnedVertices, NumExpectedUnskinned);

	CheckBufferWeights(*this, Buffer, 0, VertexIterationOrder, TEXT("Partially skinned mesh"), NumBones);

	return true;
}

PV_EXPORT_TEST(AMeshWithUnresolvedWeightsIsPartiallySkinned)
{
	using namespace PVExportTests;

	int32 NumExpectedUnskinned = 0;
	const TSharedRef<UE::Geometry::FDynamicMesh3> Mesh = MakeSkinnedMeshWithUnresolvedVertices(NumExpectedUnskinned);

	UTEST_TRUE("Some vertices resolved no weights", NumExpectedUnskinned > 0);
	UTEST_TRUE("And some resolved weights", NumExpectedUnskinned < Mesh->VertexCount());

	const TArray<int32> VertexIterationOrder = GetVertexIterationOrder(*Mesh);

	PV::Export::FPVMeshBuffer Buffer;
	AppendUnskinned(*Mesh, Buffer);

	int32 NumUnskinnedVertices = INDEX_NONE;
	UTEST_TRUE("A mesh some of whose vertices resolved no weights is partially skinned",
		PV::Export::Internal::ApplyMeshSkinWeights(*Mesh, 0, NumTestBones, Buffer, NumUnskinnedVertices)
			== EMeshSkinWeightsResult::PartiallyApplied);
	UTEST_EQUAL("Exactly the unresolved vertices are counted", NumUnskinnedVertices, NumExpectedUnskinned);

	for (int32 BufferIndex = 0; BufferIndex < VertexIterationOrder.Num(); ++BufferIndex)
	{
		const int32 VertexID = VertexIterationOrder[BufferIndex];
		const int32 NumWeights = Buffer.GetVertices()[BufferIndex].NumWeights;
		if (VertexID % 2 == 0)
		{
			UTEST_EQUAL(*FString::Printf(TEXT("Unresolved vertex %d is left unskinned"), VertexID), NumWeights, 0);
		}
		else
		{
			UTEST_TRUE(*FString::Printf(TEXT("Resolved vertex %d keeps its weights"), VertexID), NumWeights > 0);
		}
	}

	return true;
}

namespace PVExportTests
{
	constexpr int32 NumFoliagePlantBones = 4;

	static void MakeFoliageInstances(
		const TArray<int32>& InInstanceIDs,
		TArray<TArray<FTransform>>& OutTransforms,
		TArray<TArray<int32>>& OutParentBones,
		TArray<TArray<int32>>& OutIDs
	)
	{
		TArray<FTransform> Transforms;
		TArray<int32> ParentBones;
		for (int32 Index = 0; Index < InInstanceIDs.Num(); ++Index)
		{
			Transforms.Add(FTransform(FVector(Index * 10.0 + 1.0, 0.0, 2.0)));
			ParentBones.Add(Index % NumFoliagePlantBones);
		}

		OutTransforms = {MoveTemp(Transforms)};
		OutParentBones = {MoveTemp(ParentBones)};
		OutIDs = {InInstanceIDs};
	}

	static TArray<FTransform> MakePlantBoneTransforms()
	{
		TArray<FTransform> PlantBoneTransforms;
		PlantBoneTransforms.Reserve(NumFoliagePlantBones);
		for (int32 BoneIndex = 0; BoneIndex < NumFoliagePlantBones; ++BoneIndex)
		{
			PlantBoneTransforms.Add(FTransform(FVector(0.0, BoneIndex * 5.0, 0.0)));
		}
		return PlantBoneTransforms;
	}

	static PV::Export::Internal::FFoliageBoneTable MakeFoliageBoneTable(const TArray<int32>& InInstanceIDs)
	{
		TArray<TArray<FTransform>> Transforms;
		TArray<TArray<int32>> ParentBones;
		TArray<TArray<int32>> IDs;
		MakeFoliageInstances(InInstanceIDs, Transforms, ParentBones, IDs);

		return PV::Export::Internal::BuildFoliageBoneTable(NumFoliagePlantBones, Transforms, ParentBones, IDs);
	}

	static TArray<PV::Facades::FBoneNode> MakePlantBoneNodes()
	{
		TArray<PV::Facades::FBoneNode> BoneNodes;
		BoneNodes.Reserve(NumFoliagePlantBones);
		for (int32 BoneIndex = 0; BoneIndex < NumFoliagePlantBones; ++BoneIndex)
		{
			PV::Facades::FBoneNode& BoneNode = BoneNodes.AddDefaulted_GetRef();
			BoneNode.BoneIndex = BoneIndex;
			BoneNode.ParentBoneIndex = BoneIndex == 0 ? INDEX_NONE : BoneIndex - 1;
			BoneNode.BoneName = *FString::Printf(TEXT("Branch_%d"), BoneIndex);
		}
		return BoneNodes;
	}
}

PV_EXPORT_TEST(FoliageBonesFollowThePlantPrefixAndSitOnTheirInstancePivot)
{
	using namespace PVExportTests;

	const TArray<FTransform> PlantBoneTransforms = MakePlantBoneTransforms();

	TArray<TArray<FTransform>> InstanceTransforms;
	TArray<TArray<int32>> ParentBones;
	TArray<TArray<int32>> IDs;
	MakeFoliageInstances({0, 1, 2, 3, 4}, InstanceTransforms, ParentBones, IDs);

	const PV::Export::Internal::FFoliageBoneTable Table =
		PV::Export::Internal::BuildFoliageBoneTable(NumFoliagePlantBones, InstanceTransforms, ParentBones, IDs);

	UTEST_EQUAL("One foliage bone per instance", Table.Num(), 5);
	UTEST_TRUE("Every instance carries a usable id", Table.bAllIdentified);

	for (int32 Ordinal = 0; Ordinal < Table.Num(); ++Ordinal)
	{
		const FString What = FString::Printf(TEXT("Foliage bone %d"), Ordinal);
		const int32 ParentBone = Ordinal % NumFoliagePlantBones;
		const FTransform& InstancePivot = InstanceTransforms[0][Ordinal];

		UTEST_FALSE(What + TEXT(" has a pivot clear of its branch bone"),
			InstancePivot.Equals(PlantBoneTransforms[ParentBone]));

		UTEST_EQUAL(What + TEXT(" hangs off its branch bone"), Table.ParentBones[Ordinal], ParentBone);
		UTEST_TRUE(What + TEXT(" sits on its instance pivot"), Table.Transforms[Ordinal].Equals(InstancePivot));
		UTEST_EQUAL(What + TEXT(" is addressed after the plant prefix"),
			Table.BoneByInstanceID[Ordinal], NumFoliagePlantBones + Ordinal);
	}

	return true;
}

PV_EXPORT_TEST(FoliageInstancesBindByIdentityRatherThanOrdinal)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({0, 1, 2, 3, 4});

	TArray<TArray<FTransform>> SparseTransforms;
	TArray<TArray<int32>> SparseParentBones;
	TArray<TArray<int32>> SparseIDs;
	MakeFoliageInstances({0, 2, 4}, SparseTransforms, SparseParentBones, SparseIDs);

	TArray<TArray<int32>> InstanceBones;
	const int32 NumDropped = PV::Export::Internal::ResolveFoliageInstanceBones(
		Table, NumFoliagePlantBones, SparseTransforms, SparseIDs, InstanceBones);

	UTEST_EQUAL("Every instance of the sparse set resolves a bone", NumDropped, 0);
	UTEST_EQUAL("The palette entry survives", InstanceBones.Num(), 1);
	UTEST_TRUE("Each instance binds to the bone its own id owns",
		InstanceBones[0] == TArray<int32>({NumFoliagePlantBones + 0, NumFoliagePlantBones + 2, NumFoliagePlantBones + 4}));
	UTEST_EQUAL("Transforms stay in lockstep with the bones", SparseTransforms[0].Num(), InstanceBones[0].Num());

	return true;
}

PV_EXPORT_TEST(FoliageInstancesTheSourceLODHasNoBoneForAreDropped)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({0, 1, 2});

	TArray<TArray<FTransform>> Transforms;
	TArray<TArray<int32>> ParentBones;
	TArray<TArray<int32>> IDs;
	MakeFoliageInstances({0, 99, 2}, Transforms, ParentBones, IDs);

	TArray<TArray<int32>> InstanceBones;
	const int32 NumDropped = PV::Export::Internal::ResolveFoliageInstanceBones(
		Table, NumFoliagePlantBones, Transforms, IDs, InstanceBones);

	UTEST_EQUAL("The unmatched instance is dropped", NumDropped, 1);
	UTEST_TRUE("The matched instances keep their own bones",
		InstanceBones[0] == TArray<int32>({NumFoliagePlantBones + 0, NumFoliagePlantBones + 2}));
	UTEST_EQUAL("Its transform is dropped alongside it", Transforms[0].Num(), 2);

	return true;
}

PV_EXPORT_TEST(FoliagePredatingInstanceIdsBindsByOrdinal)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({INDEX_NONE, INDEX_NONE, INDEX_NONE});
	UTEST_FALSE("Unidentified instances are flagged", Table.bAllIdentified);
	UTEST_EQUAL("They still each get a bone", Table.Num(), 3);

	TArray<TArray<FTransform>> Transforms;
	TArray<TArray<int32>> ParentBones;
	TArray<TArray<int32>> IDs;
	MakeFoliageInstances({INDEX_NONE, INDEX_NONE, INDEX_NONE}, Transforms, ParentBones, IDs);

	TArray<TArray<int32>> InstanceBones;
	const int32 NumDropped = PV::Export::Internal::ResolveFoliageInstanceBones(
		Table, NumFoliagePlantBones, Transforms, IDs, InstanceBones);

	UTEST_EQUAL("Nothing is dropped", NumDropped, 0);
	UTEST_TRUE("Instances bind in order",
		InstanceBones[0] == TArray<int32>({NumFoliagePlantBones + 0, NumFoliagePlantBones + 1, NumFoliagePlantBones + 2}));

	return true;
}

PV_EXPORT_TEST(DuplicateInstanceIdsFallBackToOrdinalRatherThanCollide)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({7, 7, 9});
	UTEST_FALSE("Colliding ids are flagged", Table.bAllIdentified);
	UTEST_EQUAL("Every instance still gets its own bone", Table.Num(), 3);

	return true;
}

PV_EXPORT_TEST(SeededChainBonesNameFoliageAfterTheirBoneIndex)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({0, 1});

	const TArray<PV::Facades::FBoneNode> BoneNodes = MakePlantBoneNodes();

	PV::Export::FPVMeshBuffer Buffer;
	PV::Export::Internal::SeedChainBones(BoneNodes, MakePlantBoneTransforms(), Table, Buffer);

	UTEST_EQUAL("The buffer holds the plant prefix and the chain's foliage bones",
		Buffer.NumBones(), NumFoliagePlantBones + Table.Num());

	const TArray<PV::Export::FPVMeshBone>& Bones = Buffer.GetBones();
	for (int32 BoneIndex = 0; BoneIndex < NumFoliagePlantBones; ++BoneIndex)
	{
		UTEST_EQUAL(FString::Printf(TEXT("Plant bone %d keeps its name"), BoneIndex),
			Bones[BoneIndex].BoneName, FName(*FString::Printf(TEXT("Branch_%d"), BoneIndex)));
	}

	for (int32 Ordinal = 0; Ordinal < Table.Num(); ++Ordinal)
	{
		const int32 BoneIndex = NumFoliagePlantBones + Ordinal;
		const FString What = FString::Printf(TEXT("Foliage bone %d"), BoneIndex);

		UTEST_EQUAL(What + TEXT(" is named after its bone index"),
			Bones[BoneIndex].BoneName, FName(*FString::Printf(TEXT("Foliage_%d"), BoneIndex)));
		UTEST_EQUAL(What + TEXT(" keeps its branch parent"), Bones[BoneIndex].BoneParent, Table.ParentBones[Ordinal]);
		UTEST_TRUE(What + TEXT(" is seeded with the table transform"),
			Bones[BoneIndex].BoneTransform.Equals(Table.Transforms[Ordinal]));
	}

	return true;
}

PV_EXPORT_TEST(UnidentifiedFoliageWithAMismatchedCountDropsRatherThanMisbinds)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE});
	UTEST_FALSE("The source LOD is unidentified", Table.bAllIdentified);

	TArray<TArray<FTransform>> Transforms;
	TArray<TArray<int32>> ParentBones;
	TArray<TArray<int32>> IDs;
	MakeFoliageInstances({INDEX_NONE, INDEX_NONE}, Transforms, ParentBones, IDs);

	TArray<TArray<int32>> InstanceBones;
	const int32 NumDropped = PV::Export::Internal::ResolveFoliageInstanceBones(
		Table, NumFoliagePlantBones, Transforms, IDs, InstanceBones);

	UTEST_EQUAL("An unidentified LOD whose count differs is dropped rather than mis-bound", NumDropped, 2);
	UTEST_EQUAL("Nothing is appended for it", Transforms[0].Num(), 0);

	return true;
}

PV_EXPORT_TEST(IdentifiableInstancesSurviveOneUnidentifiedSibling)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({0, INDEX_NONE, 2, 3});
	UTEST_FALSE("The source LOD is not fully identified", Table.bAllIdentified);
	UTEST_EQUAL("The identifiable instances are still mapped", Table.BoneByInstanceID.Num(), 3);

	TArray<TArray<FTransform>> Transforms;
	TArray<TArray<int32>> ParentBones;
	TArray<TArray<int32>> IDs;
	MakeFoliageInstances({3, 0}, Transforms, ParentBones, IDs);

	TArray<TArray<int32>> InstanceBones;
	const int32 NumDropped = PV::Export::Internal::ResolveFoliageInstanceBones(
		Table, NumFoliagePlantBones, Transforms, IDs, InstanceBones);

	UTEST_EQUAL("Both identifiable instances resolve", NumDropped, 0);
	UTEST_TRUE("Each binds to the bone its own id owns",
		InstanceBones[0] == TArray<int32>({NumFoliagePlantBones + 3, NumFoliagePlantBones + 0}));

	return true;
}

PV_EXPORT_TEST(DedicatedFoliageBonesBindEachInstanceAfterThePlantPrefix)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({0, 1, 2, 3, 4});

	TArray<TArray<FTransform>> Transforms;
	TArray<TArray<int32>> ParentBones;
	TArray<TArray<int32>> IDs;
	MakeFoliageInstances({0, 1, 2, 3, 4}, Transforms, ParentBones, IDs);

	TArray<TArray<int32>> BindBones;
	const int32 NumDropped = PV::Export::Internal::ResolveFoliageBindBones(
		Table, NumFoliagePlantBones, /*bInCreateDedicatedBones=*/true, ParentBones, IDs, Transforms, BindBones);

	UTEST_EQUAL("Every identified instance resolves a bone", NumDropped, 0);

	UTEST_EQUAL("Bones stay in lockstep with the transforms", BindBones[0].Num(), Transforms[0].Num());

	for (int32 Ordinal = 0; Ordinal < BindBones[0].Num(); ++Ordinal)
	{
		UTEST_EQUAL(FString::Printf(TEXT("Instance %d binds to a foliage bone of its own"), Ordinal),
			BindBones[0][Ordinal], NumFoliagePlantBones + Ordinal);
	}

	return true;
}

PV_EXPORT_TEST(BranchBoneModeBindsFoliageToItsBranchBone)
{
	using namespace PVExportTests;

	const PV::Export::Internal::FFoliageBoneTable Table = MakeFoliageBoneTable({0, 1, 2, 3, 4});

	TArray<TArray<FTransform>> Transforms;
	TArray<TArray<int32>> ParentBones;
	TArray<TArray<int32>> IDs;
	MakeFoliageInstances({0, 1, 2, 3, 4}, Transforms, ParentBones, IDs);

	TArray<TArray<int32>> BindBones;
	const int32 NumDropped = PV::Export::Internal::ResolveFoliageBindBones(
		Table, NumFoliagePlantBones, /*bInCreateDedicatedBones=*/false, ParentBones, IDs, Transforms, BindBones);

	UTEST_EQUAL("A branch bone always exists, so nothing is dropped", NumDropped, 0);
	UTEST_TRUE("Every instance binds to its branch bone", BindBones == ParentBones);
	UTEST_EQUAL("No transform is trimmed", Transforms[0].Num(), 5);

	for (const int32 BoneIndex : BindBones[0])
	{
		UTEST_TRUE("A branch bone sits inside the plant prefix", BoneIndex < NumFoliagePlantBones);
	}

	return true;
}

PV_EXPORT_TEST(BranchBoneModeLeavesTheSkeletonAtThePlantBones)
{
	using namespace PVExportTests;

	PV::Export::FPVMeshBuffer Buffer;
	PV::Export::Internal::SeedChainBones(
		MakePlantBoneNodes(), MakePlantBoneTransforms(), PV::Export::Internal::FFoliageBoneTable(), Buffer);

	UTEST_EQUAL("An empty foliage bone table seeds the plant bones alone", Buffer.NumBones(), NumFoliagePlantBones);

	return true;
}

namespace PVExportTests
{
	// Groups are relative to the skeleton's own root scales, so these values are the fixture's.
	const TArray<int32> MockTreeSimulationGroups = {0, 1, 2, 1};

	static PV::Facades::FBoneNode MakeWindBone(const int32 InBoneIndex, const int32 InBranchIndex)
	{
		PV::Facades::FBoneNode BoneNode;
		BoneNode.BoneIndex = InBoneIndex;
		BoneNode.ParentBoneIndex = InBoneIndex == 0 ? INDEX_NONE : InBoneIndex - 1;
		BoneNode.BranchIndex = InBranchIndex;
		BoneNode.BoneName = *FString::Printf(TEXT("Bone_%d"), InBoneIndex);

		return BoneNode;
	}
}

PV_EXPORT_TEST(WindGroupsCoverEveryBranchAndStartAtTheThickest)
{
	const TSharedRef<FManagedArrayCollection> Skeleton = PVTestFixtures::MakeSkeleton();
	const TArray<int32> Groups = PV::Export::Internal::ComputeBranchSimulationGroups(*Skeleton);

	UTEST_EQUAL("Every branch is grouped", Groups.Num(), PVMockTree::BranchPointIndices.Num());

	for (int32 BranchIndex = 0; BranchIndex < Groups.Num(); ++BranchIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Branch %d lands in one of the three simulation groups"), BranchIndex),
			Groups[BranchIndex] >= 0 && Groups[BranchIndex] <= 2);
	}

	UTEST_EQUAL("The thickest branch drives group 0", Groups[0], 0);

	return true;
}

PV_EXPORT_TEST(WindGroupsHoldTheirPinnedValuesForTheMockTree)
{
	const TSharedRef<FManagedArrayCollection> Skeleton = PVTestFixtures::MakeSkeleton();

	UTEST_TRUE("Every branch of the fixture lands in the group pinned for it",
		PV::Export::Internal::ComputeBranchSimulationGroups(*Skeleton) == PVExportTests::MockTreeSimulationGroups);

	return true;
}

PV_EXPORT_TEST(WindGroupsAreEmptyForASkeletonWithNoBranches)
{
	const FManagedArrayCollection EmptySkeleton;

	UTEST_TRUE("A skeleton with no branch topology yields no groups",
		PV::Export::Internal::ComputeBranchSimulationGroups(EmptySkeleton).IsEmpty());

	return true;
}

PV_EXPORT_TEST(AWindGroupForABranchWithNoPointsSitsAtTheThinnestEnd)
{
	const TSharedRef<FManagedArrayCollection> Skeleton = PVTestFixtures::MakeSkeleton();

	const PV::FPointScaleAttributeView PointScales = PV::FPointScaleAttribute::FindAttribute(*Skeleton);
	const PV::FBranchPointsAttributeView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(*Skeleton);
	UTEST_TRUE("The fixture carries the attributes the grouping reads", PointScales.IsValid() && BranchPoints.IsValid());

	PointScales[0] = -PVTestFixtures::RootPointScale;

	const int32 PointlessBranch = BranchPoints.Num() - 1;
	BranchPoints[PointlessBranch].Reset();

	const TArray<int32> Groups = PV::Export::Internal::ComputeBranchSimulationGroups(*Skeleton);

	UTEST_EQUAL("A branch with no points still holds its slot", Groups.Num(), PVMockTree::BranchPointIndices.Num());
	UTEST_EQUAL("And it takes the thinnest group rather than a measured one", Groups[PointlessBranch], 2);

	return true;
}

PV_EXPORT_TEST(AUniformlyThickPlantPutsEveryBranchInTheThickestGroup)
{
	const FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
	const TArray<int32> Groups = PV::Export::Internal::ComputeBranchSimulationGroups(Skeleton);

	UTEST_EQUAL("Every branch is grouped", Groups.Num(), PVMockTree::BranchPointIndices.Num());

	for (int32 BranchIndex = 0; BranchIndex < Groups.Num(); ++BranchIndex)
	{
		UTEST_EQUAL(FString::Printf(TEXT("Branch %d is no thinner than the rest"), BranchIndex), Groups[BranchIndex], 0);
	}

	return true;
}

PV_EXPORT_TEST(ASingleBranchSkeletonYieldsTheOneGroupItsTrunkDrives)
{
	const TArray<FVector3f> Points = {PVMockTree::Point0, PVMockTree::Point1, PVMockTree::Point2};
	const FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeSkeleton(Points, {{0, 1, 2}});

	const TArray<int32> Groups = PV::Export::Internal::ComputeBranchSimulationGroups(Skeleton);

	UTEST_EQUAL("The plant's one branch is the only one grouped", Groups.Num(), 1);
	UTEST_EQUAL("And a plant of one branch is all trunk", Groups[0], 0);

	return true;
}

PV_EXPORT_TEST(WindJointsNameEveryBoneThatCarriesABranch)
{
	using namespace PVExportTests;

	const TArray<PV::Facades::FBoneNode> BoneNodes = {
		MakeWindBone(0, 0),
		MakeWindBone(1, INDEX_NONE),
		MakeWindBone(2, 3),
		MakeWindBone(3, 1)
	};

	FDynamicWindSkeletalImportData ImportData;
	PV::Export::Internal::BuildWindImportData(ImportData, MockTreeSimulationGroups, BoneNodes);

	const TArray<int32> JointedBones = {0, 2, 3};
	UTEST_EQUAL("A bone naming no branch contributes no joint", ImportData.Joints.Num(), JointedBones.Num());

	for (int32 JointIndex = 0; JointIndex < ImportData.Joints.Num(); ++JointIndex)
	{
		const PV::Facades::FBoneNode& Bone = BoneNodes[JointedBones[JointIndex]];
		const FString What = FString::Printf(TEXT("Joint %d"), JointIndex);

		UTEST_EQUAL(What + TEXT(" is named after its bone"), ImportData.Joints[JointIndex].JointName, Bone.BoneName);
		UTEST_EQUAL(What + TEXT(" carries its branch's group"),
			ImportData.Joints[JointIndex].SimulationGroupIndex, MockTreeSimulationGroups[Bone.BranchIndex]);
	}

	return true;
}

PV_EXPORT_TEST(WindJointsSkipABoneNamingABranchTheGroupsDoNotCover)
{
	using namespace PVExportTests;

	const TArray<PV::Facades::FBoneNode> BoneNodes = {
		MakeWindBone(0, 0),
		MakeWindBone(1, MockTreeSimulationGroups.Num())
	};

	FDynamicWindSkeletalImportData ImportData;
	PV::Export::Internal::BuildWindImportData(ImportData, MockTreeSimulationGroups, BoneNodes);

	UTEST_EQUAL("Only the bone the groups cover emits a joint", ImportData.Joints.Num(), 1);
	UTEST_EQUAL("And it is the one whose branch is in range", ImportData.Joints[0].JointName, BoneNodes[0].BoneName);

	return true;
}

PV_EXPORT_TEST(WindJointsAreEmptyWhenTheSkeletonYieldedNoGroups)
{
	using namespace PVExportTests;

	const TArray<PV::Facades::FBoneNode> BoneNodes = {MakeWindBone(0, 0)};

	FDynamicWindSkeletalImportData ImportData;
	PV::Export::Internal::BuildWindImportData(ImportData, TConstArrayView<int32>(), BoneNodes);

	UTEST_TRUE("An ungrouped skeleton leaves the importer nothing to bind", ImportData.Joints.IsEmpty());

	return true;
}

PV_EXPORT_TEST(TheWindStageIsReportedOnlyWhenTheWindBitIsSet)
{
	PV::Export::FExportProgressHandler ProgressHandler;

	int32 NumReports = 0;
	ProgressHandler.OnExportProgressUpdate.BindLambda([&NumReports](const FText&, float) { ++NumReports; return true; });

	ProgressHandler.Initialize();
	ProgressHandler.UpdateStage(PV::Export::EExportMeshStage::ImportingDynamicWind);
	UTEST_EQUAL("An export with the wind bit clear reserves no wind stage to report", NumReports, 0);

	EnumAddFlags(ProgressHandler.ExportMeshStageMask, PV::Export::EExportMeshStageMask::ImportDynamicWind);
	ProgressHandler.Initialize();
	ProgressHandler.UpdateStage(PV::Export::EExportMeshStage::ImportingDynamicWind);
	UTEST_EQUAL("And one with it set reports the stage", NumReports, 1);

	return true;
}

#undef PV_EXPORT_TEST

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
