// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "BoneWeights.h"
#include "PCGContext.h"
#include "PCGData.h"
#include "SkeletalMeshAttributes.h"

#include "Containers/BitArray.h"

#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "DataTypes/PVImportedMeshData.h"
#include "DataTypes/PVImportedMeshLODData.h"
#include "DataTypes/PVLODData.h"
#include "DataTypes/PVMeshData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"

#include "Facades/PVAttributesNames.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVAttributesHelper.h"
#include "Helpers/PVMeshSkinning.h"

#include "Implementations/PVBoneBuilder.h"
#include "Implementations/PVMeshBuilder.h"

#include "Nodes/PVMeshBuilderSettings.h"

#include "Tests/PVLODTestFixtures.h"
#include "Tests/PVTestsCommon.h"

#include "Utils/PVAttributes.h"

#define PV_IMPORTED_LOD_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(MeshBuilderImportedLOD, TestName)

namespace PVMeshBuilderImportedLODTests
{
	using namespace PVTestFixtures;

	constexpr float IdentityTolerance = 0.5f;

	constexpr int32 SharedRingVertices = 5;

	struct FMesherSkeletons
	{
		FManagedArrayCollection Base;
		FManagedArrayCollection Original;
		TArray<int32> RefinedToOriginalPoint;
	};

	static int32 NumPoints(const FManagedArrayCollection& InCollection)
	{
		return InCollection.NumElements(PV::GroupNames::PointGroup);
	}

	static int32 NumPoints(const FPVLODData& InLOD)
	{
		return InLOD.Skeleton.IsValid() ? NumPoints(InLOD.GetSkeletonCollection()) : 0;
	}

	static int32 NumBones(const FManagedArrayCollection& InCollection)
	{
		return InCollection.NumElements(PV::GroupNames::BonesGroup);
	}

	static TArray<FVector3f> CollectPositions(const FManagedArrayCollection& InCollection)
	{
		const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(InCollection);

		TArray<FVector3f> Collected;
		if (!Positions)
		{
			return Collected;
		}

		Collected.Reserve(Positions.Num());
		for (int32 PointIndex = 0; PointIndex < Positions.Num(); ++PointIndex)
		{
			Collected.Add(Positions[PointIndex]);
		}

		return Collected;
	}

	static TArray<int32> CollectInsertedPointIndices(const FManagedArrayCollection& InCollection)
	{
		const PV::FPointNjordPixelIndexAttributeConstView NjordPixelIndex = PV::FPointNjordPixelIndexAttribute::FindAttribute(InCollection);

		TArray<int32> Inserted;
		for (int32 PointIndex = 0; PointIndex < NjordPixelIndex.Num(); ++PointIndex)
		{
			if (!PV::AttributesHelper::IsOriginalSkeletonPoint(NjordPixelIndex[PointIndex]))
			{
				Inserted.Add(PointIndex);
			}
		}

		return Inserted;
	}

	static TArray<int32> CollectBranchTipPoints(const FManagedArrayCollection& InCollection)
	{
		const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(InCollection);

		TArray<int32> TipPoints;
		for (int32 BranchIndex = 0; BranchIndex < BranchPoints.Num(); ++BranchIndex)
		{
			if (BranchPoints[BranchIndex].Num() > 0)
			{
				TipPoints.AddUnique(BranchPoints[BranchIndex].Last());
			}
		}

		return TipPoints;
	}

	static void RenumberBuds(FManagedArrayCollection& OutSkeleton, const TConstArrayView<int32> InPointIndices)
	{
		const PV::FPointBudNumberAttributeView BudNumbers = PV::FPointBudNumberAttribute::GetAttribute(OutSkeleton);
		if (!BudNumbers.IsValid())
		{
			return;
		}

		int32 NextBudNumber = 0;
		for (int32 PointIndex = 0; PointIndex < BudNumbers.Num(); ++PointIndex)
		{
			NextBudNumber = FMath::Max(NextBudNumber, BudNumbers[PointIndex] + 1);
		}

		for (const int32 PointIndex : InPointIndices)
		{
			if (BudNumbers.IsValidIndex(PointIndex))
			{
				BudNumbers[PointIndex] = NextBudNumber++;
			}
		}
	}

	static TArray<FVector3f> MakeBoundVertices(const FManagedArrayCollection& InSkeleton)
	{
		const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(InSkeleton);

		TArray<FVector3f> Vertices;
		if (!Positions)
		{
			return Vertices;
		}

		Vertices.Reserve(Positions.Num());
		for (int32 PointIndex = 0; PointIndex < Positions.Num(); ++PointIndex)
		{
			Vertices.Add(Positions[PointIndex] + FVector3f(ImportedRingRadius, 0.0f, 0.0f));
		}

		return Vertices;
	}

	static FPVMeshBuilderLODParams MakeFlaggedLODParams(const bool bInUseImportedMesh)
	{
		FPVMeshBuilderLODParams LODParams = MakeLODParams(0.0f, 0.0f);
		LODParams.bUseImportedMesh = bInUseImportedMesh;

		return LODParams;
	}

	static TArray<FPVMeshBuilderLODParams> MakeFlaggedLODParams(const TConstArrayView<bool> InUseImportedMesh)
	{
		TArray<FPVMeshBuilderLODParams> LODParams;
		LODParams.Reserve(InUseImportedMesh.Num());
		for (const bool bUseImportedMesh : InUseImportedMesh)
		{
			LODParams.Add(MakeFlaggedLODParams(bUseImportedMesh));
		}

		return LODParams;
	}

	static TArray<const FManagedArrayCollection*> MakeChainView(const UPVImportedMeshLODData* InChain)
	{
		TArray<const FManagedArrayCollection*> Meshes;
		if (!InChain)
		{
			return Meshes;
		}

		const TArray<FPVLODMeshEntry>& Entries = InChain->GetLODEntries();
		Meshes.Reserve(Entries.Num());
		for (const FPVLODMeshEntry& Entry : Entries)
		{
			Meshes.Add(Entry.Mesh.Get());
		}

		return Meshes;
	}

	static bool BuildMesherSkeletons(const FManagedArrayCollection& InSkeletonCollection, const FPVMeshBuilderParams& InParams,
	                                 FMesherSkeletons& OutSkeletons)
	{
		const FManagedArrayCollection EmptyPlantProfile;
		if (!FPVMeshBuilder::BuildSharedBaseSkeleton(InSkeletonCollection, EmptyPlantProfile, InParams, SkeletonResolution, OutSkeletons.Base))
		{
			return false;
		}

		return FPVBoneBuilder::RecreateOriginalSkeleton(OutSkeletons.Base, OutSkeletons.Original, &OutSkeletons.RefinedToOriginalPoint);
	}

	static void GenerateFromSkeletons(FMesherSkeletons& InOutSkeletons, const FPVMeshBuilderParams& InParams,
	                                  const TConstArrayView<FPVMeshBuilderLODParams> InLODParams,
	                                  const TConstArrayView<const FManagedArrayCollection*> InImportedLODMeshes,
	                                  TArray<FPVLODData>& OutLODs)
	{
		const FManagedArrayCollection EmptyPlantProfile;
		FPVMeshBuilder::GenerateMeshLODs(MoveTemp(InOutSkeletons.Base), EmptyPlantProfile, InParams, InLODParams,
			InImportedLODMeshes, &InOutSkeletons.Original, InOutSkeletons.RefinedToOriginalPoint, OutLODs);
	}

	static bool GenerateImportedChain(const FManagedArrayCollection& InSkeletonCollection, const FPVMeshBuilderParams& InParams,
	                                  const TConstArrayView<FPVMeshBuilderLODParams> InLODParams,
	                                  const TConstArrayView<const FManagedArrayCollection*> InImportedLODMeshes,
	                                  TArray<FPVLODData>& OutLODs)
	{
		FMesherSkeletons Skeletons;
		if (!BuildMesherSkeletons(InSkeletonCollection, InParams, Skeletons))
		{
			return false;
		}

		GenerateFromSkeletons(Skeletons, InParams, InLODParams, InImportedLODMeshes, OutLODs);

		return true;
	}

	static UPVGrowthData* MakeGrowthData(const FManagedArrayCollection& InSkeletonCollection)
	{
		UPVGrowthData* GrowthData = NewObject<UPVGrowthData>();
		GrowthData->Initialize(FManagedArrayCollection(InSkeletonCollection));

		return GrowthData;
	}

	static TUniquePtr<FPCGContext> RunMeshBuilder(const UPCGData* InSource, const TConstArrayView<bool> InUseImportedMesh)
	{
		PCGTestsCommon::FTestData TestData;
		UPVMeshBuilderSettings* Settings = PCGTestsCommon::GenerateSettings<UPVMeshBuilderSettings>(TestData);

		Settings->MesherSettings = MakeParams();
		Settings->LODSettings.SkeletonResolution = SkeletonResolution;
		Settings->LODSettings.LODs = MakeFlaggedLODParams(InUseImportedMesh);

		Settings->bCreateBones = false;

		FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
		Input.Pin = PCGPinConstants::DefaultInputLabel;
		Input.Data = InSource;

		const FPCGElementPtr Element = TestData.Settings->GetElement();

		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		while (!Element->Execute(Context.Get())) {}

		return Context;
	}

	static const UPVMeshData* FindMeshOutput(const FPCGContext& InContext)
	{
		for (const FPCGTaggedData& Output : InContext.OutputData.TaggedData)
		{
			if (Output.Pin == PCGPinConstants::DefaultOutputLabel)
			{
				return Cast<UPVMeshData>(Output.Data.Get());
			}
		}

		return nullptr;
	}

	static int32 DeformAndCountDisplaced(const FManagedArrayCollection& InMeshData, const FManagedArrayCollection& InTarget,
	                                     const TArray<FVector3f>& InVertices, TArray<FVector3f>& OutDeformed)
	{
		OutDeformed = InVertices;

		TArray<FVector3f> Normals;
		Normals.Init(FVector3f::UpVector, InVertices.Num());
		if (!PV::MeshSkinning::DeformVertices(InMeshData, InTarget, OutDeformed, Normals))
		{
			return INDEX_NONE;
		}

		int32 NumDisplaced = 0;
		for (int32 VertexIndex = 0; VertexIndex < InVertices.Num(); ++VertexIndex)
		{
			NumDisplaced += OutDeformed[VertexIndex].Equals(InVertices[VertexIndex], IdentityTolerance) ? 0 : 1;
		}

		return NumDisplaced;
	}
}

PV_IMPORTED_LOD_TEST(EveryLODReusesItsOwnImportedEntry)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 3);
	UTEST_NOT_NULL("Imported chain built", Chain);
	UTEST_EQUAL("Imported chain entry count", Chain->GetNumLODs(), 3);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams({true, true, true}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("One LOD per authored entry", LODs.Num(), 3);

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		UTEST_TRUE(What + TEXT(" carries a skeleton and a mesh"), LODs[LODIndex].IsValid());
		UTEST_TRUE(What + TEXT(" carries geometry"), LODs[LODIndex].Mesh->TriangleCount() > 0);
		UTEST_TRUE(What + TEXT(" reused imported geometry"), HasImportedProvenance(LODs[LODIndex]));
	}

	for (int32 LODIndex = 1; LODIndex < LODs.Num(); ++LODIndex)
	{
		const int32 Coarser = CountMeshPartVertices(LODs[LODIndex], EPVMeshPartType::Imported);
		const int32 Finer = CountMeshPartVertices(LODs[LODIndex - 1], EPVMeshPartType::Imported);

		UTEST_TRUE(FString::Printf(TEXT("LOD %d carries imported vertices"), LODIndex), Coarser > 0);
		UTEST_TRUE(FString::Printf(TEXT("LOD %d took a coarser entry than LOD %d"), LODIndex, LODIndex - 1), Coarser < Finer);
	}

	return true;
}

PV_IMPORTED_LOD_TEST(ClearingTheFlagSynthesizesEveryLOD)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 3);
	UTEST_NOT_NULL("Imported chain built", Chain);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams({false, false, false}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("One LOD per authored entry", LODs.Num(), 3);

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		UTEST_TRUE(What + TEXT(" carries a skeleton and a mesh"), LODs[LODIndex].IsValid());
		UTEST_TRUE(What + TEXT(" carries geometry"), LODs[LODIndex].Mesh->TriangleCount() > 0);
		UTEST_FALSE(What + TEXT(" reused imported geometry"), HasImportedProvenance(LODs[LODIndex]));
	}

	return true;
}

PV_IMPORTED_LOD_TEST(TheFlagIsHonouredPerLOD)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 3);
	UTEST_NOT_NULL("Imported chain built", Chain);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams({true, false, true}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("One LOD per authored entry", LODs.Num(), 3);

	UTEST_TRUE("LOD 0 reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_FALSE("LOD 1 synthesized", HasImportedProvenance(LODs[1]));
	UTEST_TRUE("LOD 2 reused imported geometry", HasImportedProvenance(LODs[2]));

	UTEST_TRUE("LOD 2 took a coarser entry than LOD 0",
		CountMeshPartVertices(LODs[2], EPVMeshPartType::Imported) < CountMeshPartVertices(LODs[0], EPVMeshPartType::Imported));

	return true;
}

PV_IMPORTED_LOD_TEST(LODsBeyondTheChainSynthesize)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 2);
	UTEST_NOT_NULL("Imported chain built", Chain);
	UTEST_EQUAL("Imported chain entry count", Chain->GetNumLODs(), 2);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams({true, true, true, true}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("The Mesh Builder emits the LODs it authors, not the entries it was given", LODs.Num(), 4);

	UTEST_TRUE("LOD 0 reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("LOD 1 reused imported geometry", HasImportedProvenance(LODs[1]));
	UTEST_FALSE("LOD 2 has no entry to reuse", HasImportedProvenance(LODs[2]));
	UTEST_FALSE("LOD 3 has no entry to reuse", HasImportedProvenance(LODs[3]));

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("LOD %d carries geometry"), LODIndex),
			LODs[LODIndex].IsValid() && LODs[LODIndex].Mesh->TriangleCount() > 0);
	}

	return true;
}

PV_IMPORTED_LOD_TEST(EntriesBeyondTheAuthoredLODsAreIgnored)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 5);
	UTEST_NOT_NULL("Imported chain built", Chain);
	UTEST_EQUAL("Imported chain entry count", Chain->GetNumLODs(), 5);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams({true, true}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("A longer chain does not lengthen the LOD chain", LODs.Num(), 2);

	UTEST_TRUE("LOD 0 reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("LOD 1 reused imported geometry", HasImportedProvenance(LODs[1]));

	UTEST_TRUE("LOD 1 took a coarser entry than LOD 0",
		CountMeshPartVertices(LODs[1], EPVMeshPartType::Imported) < CountMeshPartVertices(LODs[0], EPVMeshPartType::Imported));

	return true;
}

PV_IMPORTED_LOD_TEST(BareSkeletonInputSynthesizesSilently)
{
	using namespace PVMeshBuilderImportedLODTests;

	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	UPVGrowthData* GrowthData = MakeGrowthData(*Skeleton);
	UTEST_NOT_NULL("Growth data built", GrowthData);

	const TUniquePtr<FPCGContext> Context = RunMeshBuilder(GrowthData, {true, true, true});

	const UPVMeshData* Mesh = FindMeshOutput(*Context);
	UTEST_NOT_NULL("The node emitted a mesh", Mesh);
	UTEST_EQUAL("Every authored LOD was still built", Mesh->NumLODs(), 3);

	for (int32 LODIndex = 0; LODIndex < Mesh->NumLODs(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		UTEST_TRUE(What + TEXT(" carries a skeleton and a mesh"), Mesh->GetLOD(LODIndex).IsValid());
		UTEST_TRUE(What + TEXT(" carries geometry"), Mesh->GetLOD(LODIndex).Mesh->TriangleCount() > 0);
		UTEST_FALSE(What + TEXT(" reused imported geometry"), HasImportedProvenance(Mesh->GetLOD(LODIndex)));
	}

	return true;
}

PV_IMPORTED_LOD_TEST(SingleImportedMeshIsAOneEntryChain)
{
	using namespace PVMeshBuilderImportedLODTests;

	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	UPVImportedMeshData* MeshData = MakeImportedMeshData(*Skeleton, SharedRingVertices);
	UTEST_NOT_NULL("Imported mesh built", MeshData);
	UTEST_TRUE("The imported mesh carries geometry", MeshData->HasMesh());

	const TUniquePtr<FPCGContext> Context = RunMeshBuilder(MeshData, {true, true, true});

	const UPVMeshData* Mesh = FindMeshOutput(*Context);
	UTEST_NOT_NULL("The node emitted a mesh", Mesh);
	UTEST_EQUAL("Every authored LOD was built", Mesh->NumLODs(), 3);

	UTEST_TRUE("LOD 0 reused the single imported mesh", HasImportedProvenance(Mesh->GetLOD(0)));
	UTEST_FALSE("LOD 1 has no entry to reuse", HasImportedProvenance(Mesh->GetLOD(1)));
	UTEST_FALSE("LOD 2 has no entry to reuse", HasImportedProvenance(Mesh->GetLOD(2)));

	return true;
}

PV_IMPORTED_LOD_TEST(EveryLODSharesOnePointSet)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 3);
	UTEST_NOT_NULL("Imported chain built", Chain);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams({true, false, true}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("LOD count", LODs.Num(), 3);

	const TArray<FVector3f> ReferencePositions = CollectPositions(LODs[0].GetSkeletonCollection());
	UTEST_TRUE("LOD 0 carries point positions", ReferencePositions.Num() > 0);

	for (int32 LODIndex = 1; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		const TArray<FVector3f> Positions = CollectPositions(LODs[LODIndex].GetSkeletonCollection());
		UTEST_EQUAL(What + TEXT(" carries the same point count"), Positions.Num(), ReferencePositions.Num());
		UTEST_TRUE(What + TEXT(" sits on the same point positions"), Positions == ReferencePositions);
	}

	return true;
}

PV_IMPORTED_LOD_TEST(EveryLODCarriesAMeshedPointMask)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 3);
	UTEST_NOT_NULL("Imported chain built", Chain);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams({true, false, true}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("LOD count", LODs.Num(), 3);

	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		UTEST_TRUE(What + TEXT(" carries a mask covering its skeleton"), LODs[LODIndex].HasMeshedPointsMask());
		UTEST_TRUE(What + TEXT(" marked at least one point"), LODs[LODIndex].MeshedPoints.Find(true) != INDEX_NONE);
	}

	return true;
}

PV_IMPORTED_LOD_TEST(DeformResolvesAgainstTheRecreatedOriginalSkeleton)
{
	using namespace PVMeshBuilderImportedLODTests;

	FPVMeshBuilderParams Params = MakeParams();
	Params.SkeletonShaping.Entries.Reset();

	const TSharedRef<FManagedArrayCollection> BindSkeleton = MakeSkeleton();

	const TArray<FVector3f> BindVertices = MakeBoundVertices(*BindSkeleton);
	UTEST_TRUE("Bound vertices built", BindVertices.Num() > 0);

	FManagedArrayCollection MeshData;
	BuildBoundMeshData(*BindSkeleton, BindVertices, MeshData);

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*BindSkeleton, Params, Skeletons));

	UTEST_TRUE("Subdivision inserted points", NumPoints(Skeletons.Base) > NumPoints(*BindSkeleton));
	UTEST_EQUAL("The recreated skeleton carries the original point set", NumPoints(Skeletons.Original), NumPoints(*BindSkeleton));

	TArray<FVector3f> AgainstBindSkeleton;
	const int32 NumDisplacedAgainstBindSkeleton = DeformAndCountDisplaced(MeshData, *BindSkeleton, BindVertices, AgainstBindSkeleton);
	UTEST_TRUE("Deform against the unsubdivided bind skeleton ran", NumDisplacedAgainstBindSkeleton != INDEX_NONE);

	TArray<FVector3f> AgainstOriginal;
	const int32 NumDisplacedAgainstOriginal = DeformAndCountDisplaced(MeshData, Skeletons.Original, BindVertices, AgainstOriginal);
	UTEST_TRUE("Deform against the recreated skeleton ran", NumDisplacedAgainstOriginal != INDEX_NONE);

	int32 NumDivergentFromBaseline = 0;
	for (int32 VertexIndex = 0; VertexIndex < BindVertices.Num(); ++VertexIndex)
	{
		NumDivergentFromBaseline += AgainstOriginal[VertexIndex].Equals(AgainstBindSkeleton[VertexIndex], IdentityTolerance) ? 0 : 1;
	}
	UTEST_EQUAL("Every vertex lands where the unsubdivided bind skeleton puts it", NumDivergentFromBaseline, 0);
	UTEST_EQUAL("The recreated skeleton round trips no worse than the unsubdivided baseline",
		NumDisplacedAgainstOriginal, NumDisplacedAgainstBindSkeleton);

	UTEST_TRUE("The identity round trip holds for the clear majority of vertices",
		2 * NumDisplacedAgainstOriginal < BindVertices.Num());

	TArray<FVector3f> AgainstRefined;
	const int32 NumDisplacedAgainstRefined = DeformAndCountDisplaced(MeshData, Skeletons.Base, BindVertices, AgainstRefined);
	UTEST_TRUE("Deform against the refined skeleton ran", NumDisplacedAgainstRefined != INDEX_NONE);
	UTEST_TRUE("Deforming against the refined skeleton does not round trip", NumDisplacedAgainstRefined > NumDisplacedAgainstOriginal);

	return true;
}

PV_IMPORTED_LOD_TEST(BonesSkinEveryLODOfAMixedChain)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, 2);
	UTEST_NOT_NULL("Imported chain built", Chain);

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*Skeleton, Params, Skeletons));

	TArray<FPVLODData> LODs;
	GenerateFromSkeletons(Skeletons, Params, MakeFlaggedLODParams({true, false}), MakeChainView(Chain), LODs);
	UTEST_EQUAL("LOD count", LODs.Num(), 2);
	UTEST_TRUE("LOD 0 reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_FALSE("LOD 1 synthesized", HasImportedProvenance(LODs[1]));

	UTEST_TRUE("Bone hierarchy built", FPVBoneBuilder::CreateBones(Skeletons.Original, FPVBoneBuilderParams()));

	const int32 NumBoneNodes = NumBones(Skeletons.Original);
	UTEST_TRUE("The recreated skeleton carries a Bones group", NumBoneNodes > 0);

	UTEST_TRUE("Every LOD skinned", FPVBoneBuilder::SkinLODs(Skeletons.Original, LODs));

	int32 NumOutOfRangeBoneIndices = 0;
	for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		const UE::Geometry::FDynamicMesh3& Mesh = *LODs[LODIndex].Mesh;
		UTEST_NOT_NULL(What + TEXT(" mesh carries an attribute set"), Mesh.Attributes());

		const UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* SkinWeights =
			Mesh.Attributes()->GetSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName);
		UTEST_NOT_NULL(What + TEXT(" mesh carries skin weights"), SkinWeights);

		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			UE::AnimationCore::FBoneWeights Weights;
			SkinWeights->GetValue(VertexID, Weights);
			for (int32 WeightIndex = 0; WeightIndex < Weights.Num(); ++WeightIndex)
			{
				NumOutOfRangeBoneIndices += static_cast<int32>(Weights[WeightIndex].GetBoneIndex()) < NumBoneNodes ? 0 : 1;
			}
		}
	}
	UTEST_EQUAL("Every skin weight names a bone of the hierarchy", NumOutOfRangeBoneIndices, 0);

	return true;
}

PV_IMPORTED_LOD_TEST(ImportedAndSynthesizedLODsAreDistinguishable)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, TArray<int32>{SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);

	TArray<FPVLODData> Imported;
	UTEST_TRUE("Imported LOD meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams(TArray<bool>{true}),
		MakeChainView(Chain), Imported));

	TArray<FPVLODData> Synthesized;
	UTEST_TRUE("Synthesized LOD meshed", GenerateImportedChain(*Skeleton, Params, MakeFlaggedLODParams(TArray<bool>{false}),
		MakeChainView(Chain), Synthesized));

	UTEST_EQUAL("Imported LOD count", Imported.Num(), 1);
	UTEST_EQUAL("Synthesized LOD count", Synthesized.Num(), 1);
	UTEST_TRUE("The imported LOD carries a skeleton and a mesh", Imported[0].IsValid());
	UTEST_TRUE("The synthesized LOD carries a skeleton and a mesh", Synthesized[0].IsValid());

	UTEST_TRUE("Only the imported LOD carries provenance", HasImportedProvenance(Imported[0]));
	UTEST_FALSE("The synthesized LOD carries none", HasImportedProvenance(Synthesized[0]));
	UTEST_NOT_EQUAL("The two paths produce different geometry",
		Imported[0].Mesh->VertexCount(), Synthesized[0].Mesh->VertexCount());

	return true;
}

PV_IMPORTED_LOD_TEST(ReductionAppliesToTheGrownPortionOnly)
{
	using namespace PVMeshBuilderImportedLODTests;

	FPVMeshBuilderParams Params = MakeParams();
	Params.ImportBlend.bEnableBlend = false;

	const TSharedRef<FManagedArrayCollection> BindSkeleton = MakeSkeleton();
	FManagedArrayCollection GrownSkeleton(*BindSkeleton);
	RenumberBuds(GrownSkeleton, CollectBranchTipPoints(GrownSkeleton));

	const UPVImportedMeshLODData* Chain =
		MakeImportedMeshLODChain(*BindSkeleton, TArray<int32>{SharedRingVertices, SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);
	UTEST_EQUAL("Imported chain entry count", Chain->GetNumLODs(), 2);

	TArray<FPVMeshBuilderLODParams> LODParams = MakeFlaggedLODParams({true, true});
	LODParams[0].MeshDetails.MinDivisions = 12;
	LODParams[0].MeshDetails.MaxDivisions = 12;
	LODParams[1].MeshDetails.MinDivisions = 3;
	LODParams[1].MeshDetails.MaxDivisions = 3;

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(GrownSkeleton, Params, LODParams, MakeChainView(Chain), LODs));
	UTEST_EQUAL("LOD count", LODs.Num(), 2);
	UTEST_TRUE("LOD 0 reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("LOD 1 reused imported geometry", HasImportedProvenance(LODs[1]));

	const int32 FineGrown = CountMeshPartVertices(LODs[0], EPVMeshPartType::Generated);
	const int32 CoarseGrown = CountMeshPartVertices(LODs[1], EPVMeshPartType::Generated);
	UTEST_TRUE("LOD 0 synthesized a grown run", FineGrown > 0);
	UTEST_TRUE("LOD 1 synthesized a grown run", CoarseGrown > 0);
	UTEST_TRUE("The coarser LOD's grown run is cheaper", CoarseGrown < FineGrown);

	UTEST_EQUAL("The imported portion is untouched by the reduction",
		CountMeshPartVertices(LODs[1], EPVMeshPartType::Imported), CountMeshPartVertices(LODs[0], EPVMeshPartType::Imported));

	return true;
}

PV_IMPORTED_LOD_TEST(GrownRunSitsOnThePreparedSkeleton)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();

	const TSharedRef<FManagedArrayCollection> BindSkeleton = MakeSkeleton();
	FManagedArrayCollection GrownSkeleton(*BindSkeleton);
	RenumberBuds(GrownSkeleton, CollectBranchTipPoints(GrownSkeleton));

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*BindSkeleton, TArray<int32>{SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(GrownSkeleton, Params, Skeletons));

	const int32 NumBasePoints = NumPoints(Skeletons.Base);
	const TArray<FVector3f> BasePositions = CollectPositions(Skeletons.Base);
	UTEST_TRUE("The base skeleton carries points", NumBasePoints > 0);

	TArray<FPVLODData> LODs;
	GenerateFromSkeletons(Skeletons, Params, MakeFlaggedLODParams(TArray<bool>{true}), MakeChainView(Chain), LODs);
	UTEST_EQUAL("LOD count", LODs.Num(), 1);
	UTEST_TRUE("The LOD reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("The LOD synthesized a grown run", CountMeshPartVertices(LODs[0], EPVMeshPartType::Generated) > 0);

	UTEST_EQUAL("The grown pass inserted no points of its own", NumPoints(LODs[0]), NumBasePoints);
	UTEST_TRUE("The grown pass left the prepared positions alone", CollectPositions(LODs[0].GetSkeletonCollection()) == BasePositions);
	UTEST_TRUE("The mask still covers the skeleton it was sized against", LODs[0].HasMeshedPointsMask());

	return true;
}

PV_IMPORTED_LOD_TEST(RefinedToOriginalPointRoundTrips)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*Skeleton, Params, Skeletons));

	const int32 NumRefinedPoints = NumPoints(Skeletons.Base);
	const int32 NumOriginalPoints = NumPoints(Skeletons.Original);
	UTEST_EQUAL("One map entry per refined point", Skeletons.RefinedToOriginalPoint.Num(), NumRefinedPoints);
	UTEST_TRUE("Subdivision inserted points", NumRefinedPoints > NumOriginalPoints);

	const PV::FPointPositionAttributeConstView RefinedPositions = PV::FPointPositionAttribute::FindAttribute(Skeletons.Base);
	const PV::FPointPositionAttributeConstView OriginalPositions = PV::FPointPositionAttribute::FindAttribute(Skeletons.Original);
	const PV::FPointBudNumberAttributeConstView RefinedBudNumbers = PV::FPointBudNumberAttribute::FindAttribute(Skeletons.Base);
	const PV::FPointBudNumberAttributeConstView OriginalBudNumbers = PV::FPointBudNumberAttribute::FindAttribute(Skeletons.Original);
	UTEST_TRUE("Both skeletons carry positions and bud numbers",
		RefinedPositions.IsValid() && OriginalPositions.IsValid() && RefinedBudNumbers.IsValid() && OriginalBudNumbers.IsValid());

	TArray<int32> OriginalToRefinedPoint;
	OriginalToRefinedPoint.Init(INDEX_NONE, NumOriginalPoints);

	int32 NumOutOfRangeEntries = 0;
	int32 NumCollidingEntries = 0;
	for (int32 RefinedPoint = 0; RefinedPoint < NumRefinedPoints; ++RefinedPoint)
	{
		const int32 OriginalPoint = Skeletons.RefinedToOriginalPoint[RefinedPoint];
		if (OriginalPoint == INDEX_NONE)
		{
			continue;
		}

		if (!OriginalToRefinedPoint.IsValidIndex(OriginalPoint))
		{
			++NumOutOfRangeEntries;
			continue;
		}

		NumCollidingEntries += OriginalToRefinedPoint[OriginalPoint] == INDEX_NONE ? 0 : 1;
		OriginalToRefinedPoint[OriginalPoint] = RefinedPoint;
	}
	UTEST_EQUAL("Every mapped point names a point of the recreated skeleton", NumOutOfRangeEntries, 0);
	UTEST_EQUAL("No two refined points claim the same original point", NumCollidingEntries, 0);

	int32 NumUnmappedOriginalPoints = 0;
	int32 NumDisplacedOriginalPoints = 0;
	int32 NumRenumberedOriginalPoints = 0;
	for (int32 OriginalPoint = 0; OriginalPoint < NumOriginalPoints; ++OriginalPoint)
	{
		const int32 RefinedPoint = OriginalToRefinedPoint[OriginalPoint];
		if (RefinedPoint == INDEX_NONE)
		{
			++NumUnmappedOriginalPoints;
			continue;
		}

		NumDisplacedOriginalPoints += RefinedPositions[RefinedPoint] == OriginalPositions[OriginalPoint] ? 0 : 1;
		NumRenumberedOriginalPoints += RefinedBudNumbers[RefinedPoint] == OriginalBudNumbers[OriginalPoint] ? 0 : 1;
	}
	UTEST_EQUAL("Every original point maps back to a refined point", NumUnmappedOriginalPoints, 0);
	UTEST_EQUAL("A mapped pair sits at one position", NumDisplacedOriginalPoints, 0);
	UTEST_EQUAL("A mapped pair carries one bud number", NumRenumberedOriginalPoints, 0);

	return true;
}

PV_IMPORTED_LOD_TEST(CulledImportedGeometryClearsItsMeshedPoints)
{
	using namespace PVMeshBuilderImportedLODTests;

	AddExpectedErrorPlain(TEXT("no branch classified as grown"));

	FPVMeshBuilderParams Params = MakeParams();
	Params.ImportCull.bRestoreIntactShells = false;
	Params.ImportCull.bFillHoles = false;

	const TSharedRef<FManagedArrayCollection> BindSkeleton = MakeSkeleton();

	const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(*BindSkeleton);
	UTEST_TRUE("The mock tree carries branch points", BranchPoints.Num() > 0);

	const TArray<int32>& TrunkPoints = BranchPoints[0];
	UTEST_TRUE("The trunk carries enough points to edit one out", TrunkPoints.Num() > 2);

	const int32 TipPoint = TrunkPoints.Last();
	const int32 UnsupportedPoint = TrunkPoints[TrunkPoints.Num() - 2];

	FManagedArrayCollection EditedSkeleton(*BindSkeleton);
	RenumberBuds(EditedSkeleton, {UnsupportedPoint});

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*BindSkeleton, TArray<int32>{SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);

	TArray<FPVLODData> LODs;
	UTEST_TRUE("Chain meshed", GenerateImportedChain(EditedSkeleton, Params, MakeFlaggedLODParams(TArray<bool>{true}),
		MakeChainView(Chain), LODs));
	UTEST_EQUAL("LOD count", LODs.Num(), 1);
	UTEST_TRUE("The LOD reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("The mask covers the LOD's skeleton", LODs[0].HasMeshedPointsMask());

	const TBitArray<>& MeshedPoints = LODs[0].MeshedPoints;
	UTEST_TRUE("The edited point is addressable in the mask", MeshedPoints.IsValidIndex(UnsupportedPoint));
	UTEST_TRUE("The tip is addressable in the mask", MeshedPoints.IsValidIndex(TipPoint));

	UTEST_FALSE("A point whose support the edit removed is clear", MeshedPoints[UnsupportedPoint]);

	UTEST_FALSE("A point left with no surviving faces is clear", MeshedPoints[TipPoint]);

	UTEST_TRUE("The mask still reports the geometry that did survive", MeshedPoints.Find(true) != INDEX_NONE);

	return true;
}

PV_IMPORTED_LOD_TEST(FullyImportedLODMarksNoGrownPoints)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, TArray<int32>{SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*Skeleton, Params, Skeletons));

	const TArray<int32> InsertedPoints = CollectInsertedPointIndices(Skeletons.Base);
	UTEST_TRUE("Subdivision inserted points to look at", InsertedPoints.Num() > 0);

	TArray<FPVLODData> LODs;
	GenerateFromSkeletons(Skeletons, Params, MakeFlaggedLODParams(TArray<bool>{true}), MakeChainView(Chain), LODs);
	UTEST_EQUAL("LOD count", LODs.Num(), 1);
	UTEST_TRUE("The LOD reused imported geometry", HasImportedProvenance(LODs[0]));
	UTEST_EQUAL("Nothing was synthesized", CountMeshPartVertices(LODs[0], EPVMeshPartType::Generated), 0);
	UTEST_TRUE("The mask covers the LOD's skeleton", LODs[0].HasMeshedPointsMask());

	const TBitArray<>& MeshedPoints = LODs[0].MeshedPoints;

	int32 NumMarkedInsertedPoints = 0;
	for (const int32 PointIndex : InsertedPoints)
	{
		NumMarkedInsertedPoints += MeshedPoints.IsValidIndex(PointIndex) && MeshedPoints[PointIndex] ? 1 : 0;
	}
	UTEST_EQUAL("No inserted point is marked by a LOD with no grown run", NumMarkedInsertedPoints, 0);

	UTEST_TRUE("The imported term still marked the points it covers", MeshedPoints.Find(true) != INDEX_NONE);

	return true;
}

PV_IMPORTED_LOD_TEST(NullImportedEntrySynthesizesItsLOD)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, TArray<int32>{SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);

	TArray<const FManagedArrayCollection*> ChainView = MakeChainView(Chain);
	ChainView.Insert(nullptr, 0);
	UTEST_EQUAL("The chain view carries a null followed by a usable entry", ChainView.Num(), 2);

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*Skeleton, Params, Skeletons));

	TArray<FPVLODData> LODs;
	GenerateFromSkeletons(Skeletons, Params, MakeFlaggedLODParams({true, true}), ChainView, LODs);
	UTEST_EQUAL("Every authored LOD was still built", LODs.Num(), 2);

	UTEST_FALSE("LOD 0 synthesized instead of reusing the null entry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("LOD 0 carries geometry", LODs[0].IsValid() && LODs[0].Mesh->TriangleCount() > 0);
	UTEST_TRUE("LOD 1 still reused the entry that is there", HasImportedProvenance(LODs[1]));

	UTEST_TRUE("Bone hierarchy built", FPVBoneBuilder::CreateBones(Skeletons.Original, FPVBoneBuilderParams()));
	UTEST_TRUE("Every LOD skinned", FPVBoneBuilder::SkinLODs(Skeletons.Original, LODs));

	return true;
}

PV_IMPORTED_LOD_TEST(ZeroVertexImportedEntrySynthesizesItsLOD)
{
	using namespace PVMeshBuilderImportedLODTests;

	AddExpectedErrorPlain(TEXT("no geometry the deform can reuse"));

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain =
		MakeImportedMeshLODChain(*Skeleton, TArray<int32>{MinImportedRingVertices - 1, SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);
	UTEST_EQUAL("Imported chain entry count", Chain->GetNumLODs(), 2);

	const FPVLODMeshEntry* const EmptyEntry = Chain->FindLODEntry(0);
	UTEST_NOT_NULL("Entry 0 exists", EmptyEntry);
	UTEST_TRUE("Entry 0 carries a collection", EmptyEntry->Mesh.IsValid());
	UTEST_EQUAL("Entry 0 carries no vertices", EmptyEntry->Mesh->NumElements(PV::GroupNames::VerticesGroup), 0);

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*Skeleton, Params, Skeletons));

	TArray<FPVLODData> LODs;
	GenerateFromSkeletons(Skeletons, Params, MakeFlaggedLODParams({true, true}), MakeChainView(Chain), LODs);
	UTEST_EQUAL("Every authored LOD was still built", LODs.Num(), 2);

	UTEST_FALSE("LOD 0 synthesized instead of reusing the empty entry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("LOD 0 carries geometry", LODs[0].IsValid() && LODs[0].Mesh->TriangleCount() > 0);
	UTEST_TRUE("LOD 1 still reused the entry that is usable", HasImportedProvenance(LODs[1]));

	UTEST_TRUE("Bone hierarchy built", FPVBoneBuilder::CreateBones(Skeletons.Original, FPVBoneBuilderParams()));
	UTEST_TRUE("Every LOD skinned", FPVBoneBuilder::SkinLODs(Skeletons.Original, LODs));

	return true;
}

PV_IMPORTED_LOD_TEST(ImportedEntryWithNoBindPoseSynthesizesItsLOD)
{
	using namespace PVMeshBuilderImportedLODTests;

	AddExpectedErrorPlain(TEXT("no geometry the deform can reuse"));

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	FManagedArrayCollection Unbound = MakeImportedMeshCollection(*Skeleton, SharedRingVertices);
	Unbound.EmptyGroup(PV::GroupNames::BindPoseGroup);
	UTEST_TRUE("The entry still carries vertices", Unbound.NumElements(PV::GroupNames::VerticesGroup) > 0);
	UTEST_TRUE("The entry still carries its per-vertex binding", PV::FBindBudNumbersAttribute::HasAttribute(Unbound));
	UTEST_EQUAL("The entry carries no bind pose", Unbound.NumElements(PV::GroupNames::BindPoseGroup), 0);

	const FManagedArrayCollection Bound = MakeImportedMeshCollection(*Skeleton, SharedRingVertices);
	const TArray<const FManagedArrayCollection*> ChainView = {&Unbound, &Bound};

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*Skeleton, Params, Skeletons));

	TArray<FPVLODData> LODs;
	GenerateFromSkeletons(Skeletons, Params, MakeFlaggedLODParams({true, true}), ChainView, LODs);
	UTEST_EQUAL("Every authored LOD was still built", LODs.Num(), 2);

	UTEST_FALSE("LOD 0 synthesized instead of reusing the unresolvable entry", HasImportedProvenance(LODs[0]));
	UTEST_TRUE("LOD 0 carries geometry", LODs[0].IsValid() && LODs[0].Mesh->TriangleCount() > 0);
	UTEST_TRUE("LOD 1 still reused the entry that is usable", HasImportedProvenance(LODs[1]));

	UTEST_TRUE("Bone hierarchy built", FPVBoneBuilder::CreateBones(Skeletons.Original, FPVBoneBuilderParams()));
	UTEST_TRUE("Every LOD skinned", FPVBoneBuilder::SkinLODs(Skeletons.Original, LODs));

	return true;
}

PV_IMPORTED_LOD_TEST(NoAuthoredLODsAppendsNothing)
{
	using namespace PVMeshBuilderImportedLODTests;

	const FPVMeshBuilderParams Params = MakeParams();
	const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();

	const UPVImportedMeshLODData* Chain = MakeImportedMeshLODChain(*Skeleton, TArray<int32>{SharedRingVertices});
	UTEST_NOT_NULL("Imported chain built", Chain);

	FMesherSkeletons Skeletons;
	UTEST_TRUE("Skeletons prepared", BuildMesherSkeletons(*Skeleton, Params, Skeletons));

	TArray<FPVLODData> LODs;
	GenerateFromSkeletons(Skeletons, Params, TArray<FPVMeshBuilderLODParams>(), MakeChainView(Chain), LODs);
	UTEST_EQUAL("No LOD was appended", LODs.Num(), 0);

	return true;
}

#undef PV_IMPORTED_LOD_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
