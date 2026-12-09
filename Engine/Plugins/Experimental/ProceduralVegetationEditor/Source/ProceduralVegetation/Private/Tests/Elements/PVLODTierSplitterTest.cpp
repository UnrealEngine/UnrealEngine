// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "PCGContext.h"
#include "PCGData.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "PVCommon.h"

#include "Containers/BitArray.h"

#include "DataTypes/PVLODData.h"
#include "DataTypes/PVLODTier.h"
#include "DataTypes/PVMeshData.h"

#include "DynamicMesh/DynamicMesh3.h"

#include "Facades/PVAttributesNames.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Implementations/PVBoneBuilder.h"
#include "Implementations/PVMeshBuilder.h"

#include "Materials/Material.h"

#include "Nodes/PVLODTierSplitterSettings.h"

#include "Tests/PCGTestsCommon.h"
#include "Tests/PVLODTestFixtures.h"
#include "Tests/PVTestsCommon.h"

#include "UObject/UnrealType.h"

#include "Utils/PVAttributes.h"

#define PV_LOD_SPLITTER_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(LODSplitter, TestName)

namespace PVLODTierSplitterTests
{
	using namespace PVTestFixtures;

	constexpr int32 SourceLODCount = 5;

	constexpr float SplitterReductionStrength = 0.5f;

	static FPVBoneBuilderParams MakeSplitterBoneParams()
	{
		FPVBoneBuilderParams Params;
		Params.ReductionStrength = SplitterReductionStrength;

		return Params;
	}

	static TArray<FPVMeshBuilderLODParams> MakeSourceLODParams()
	{
		const TArray<TPair<float, float>> Reductions = {
			{0.00f, 0.00f},
			{0.02f, 0.25f},
			{0.05f, 0.50f},
			{0.10f, 0.75f},
			{0.20f, 1.00f}
		};

		TArray<FPVMeshBuilderLODParams> LODParams;
		LODParams.Reserve(Reductions.Num());
		for (const TPair<float, float>& Reduction : Reductions)
		{
			LODParams.Add(MakeLODParams(Reduction.Key, Reduction.Value));
		}

		return LODParams;
	}

	static TBitArray<> MakeMeshedPointsMask(const int32 InLODIndex, const int32 InNumPoints)
	{
		TBitArray<> Mask(true, InNumPoints);
		for (int32 Offset = 0; Offset < InLODIndex && Offset < InNumPoints; ++Offset)
		{
			Mask[InNumPoints - 1 - Offset] = false;
		}

		return Mask;
	}

	static const TArray<int32>& GetSourceFoliageIds(const int32 InLODIndex)
	{
		static const TArray<TArray<int32>> IdsPerLOD = {
			{10, 20, 30, 40, 50},
			{10, 30, 40, 50},
			{10, 30, 50},
			{30, 50},
			{50}
		};

		return IdsPerLOD[InLODIndex];
	}

	static void AddFoliageInstances(FManagedArrayCollection& OutSkeleton, const TConstArrayView<int32> InInstanceIds)
	{
		if (!OutSkeleton.HasGroup(PV::GroupNames::FoliageGroup))
		{
			OutSkeleton.AddGroup(PV::GroupNames::FoliageGroup);
		}

		const int32 FirstIndex = OutSkeleton.AddElements(InInstanceIds.Num(), PV::GroupNames::FoliageGroup);

		const PV::FFoliageInstanceIDAttributeView InstanceIds = PV::FFoliageInstanceIDAttribute::AddAttribute(OutSkeleton, INDEX_NONE);
		for (int32 Offset = 0; Offset < InInstanceIds.Num(); ++Offset)
		{
			InstanceIds[FirstIndex + Offset] = InInstanceIds[Offset];
		}
	}

	static int32 NumPoints(const FPVLODData& InLOD)
	{
		return InLOD.Skeleton.IsValid() ? InLOD.Skeleton->NumElements(PV::GroupNames::PointGroup) : 0;
	}

	static int32 NumBones(const FManagedArrayCollection& InCollection)
	{
		return InCollection.NumElements(PV::GroupNames::BonesGroup);
	}

	static TArray<int32> GetFoliageIds(const FPVLODData& InLOD)
	{
		TArray<int32> Ids;
		if (!InLOD.Skeleton.IsValid())
		{
			return Ids;
		}

		const PV::FFoliageInstanceIDAttributeConstView InstanceIds =
			PV::FFoliageInstanceIDAttribute::FindAttribute(InLOD.GetSkeletonCollection());
		if (!InstanceIds.IsValid())
		{
			return Ids;
		}

		Ids.Reserve(InstanceIds.Num());
		for (int32 InstanceIndex = 0; InstanceIndex < InstanceIds.Num(); ++InstanceIndex)
		{
			Ids.Add(InstanceIds[InstanceIndex]);
		}

		return Ids;
	}

	static bool LODsAreDistinguishable(const FPVLODData& InLeft, const FPVLODData& InRight)
	{
		if (!InLeft.IsValid() || !InRight.IsValid())
		{
			return false;
		}

		return InLeft.MeshedPoints != InRight.MeshedPoints
			|| InLeft.Mesh->VertexCount() != InRight.Mesh->VertexCount()
			|| InLeft.Mesh->TriangleCount() != InRight.Mesh->TriangleCount();
	}

	static void CheckLODMatchesSource(FAutomationTestBase& InTest, const FPVLODData& InEmitted, const FPVLODData& InSource, const FString& InWhat)
	{
		InTest.TestTrue(InWhat + TEXT(" carries a skeleton and a mesh"), InEmitted.IsValid());
		if (!InEmitted.IsValid() || !InSource.IsValid())
		{
			return;
		}

		InTest.TestEqual(InWhat + TEXT(" vertex count"), InEmitted.Mesh->VertexCount(), InSource.Mesh->VertexCount());
		InTest.TestEqual(InWhat + TEXT(" triangle count"), InEmitted.Mesh->TriangleCount(), InSource.Mesh->TriangleCount());
		InTest.TestEqual(InWhat + TEXT(" skeleton point count"), NumPoints(InEmitted), NumPoints(InSource));
		InTest.TestEqual(InWhat + TEXT(" material slot count"), InEmitted.MaterialPaths.Num(), InSource.MaterialPaths.Num());
		InTest.TestTrue(InWhat + TEXT(" meshed point mask"), InEmitted.MeshedPoints == InSource.MeshedPoints);
		InTest.TestTrue(InWhat + TEXT(" skeleton contents"), InEmitted.GetSkeletonCollection() == InSource.GetSkeletonCollection());
	}

	static UPVMeshData* MakeSourceChain(const bool bInCreateBones, const bool bInAddFoliage)
	{
		const FPVMeshBuilderParams Params = MakeParams();

		FManagedArrayCollection BaseSkeleton;
		if (!BuildBase(Params, BaseSkeleton))
		{
			return nullptr;
		}

		const TArray<FPVMeshBuilderLODParams> LODParams = MakeSourceLODParams();

		TArray<FPVLODData> LODs;
		const FManagedArrayCollection EmptyPlantProfile;
		FPVMeshBuilder::GenerateMeshLODs(MoveTemp(BaseSkeleton), EmptyPlantProfile, Params, LODParams, LODs);
		if (LODs.Num() != SourceLODCount)
		{
			return nullptr;
		}

		for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
		{
			FPVLODData& LOD = LODs[LODIndex];
			if (!LOD.IsValid())
			{
				return nullptr;
			}

			LOD.MeshedPoints = MakeMeshedPointsMask(LODIndex, NumPoints(LOD));

			if (bInAddFoliage)
			{
				AddFoliageInstances(*LOD.Skeleton, GetSourceFoliageIds(LODIndex));
			}
		}

		UPVMeshData* Chain = NewObject<UPVMeshData>();
		Chain->InitializeLODs(MoveTemp(LODs));

		if (bInCreateBones)
		{
			if (!FPVBoneBuilder::BuildAndSkin(*Chain, FPVBoneBuilderParams()))
			{
				return nullptr;
			}

			return Chain;
		}

		FManagedArrayCollection OriginalSkeleton;
		if (!FPVBoneBuilder::RecreateOriginalSkeleton(Chain->GetLOD(0).GetSkeletonCollection(), OriginalSkeleton))
		{
			return nullptr;
		}
		Chain->Initialize(MoveTemp(OriginalSkeleton));

		return Chain;
	}

	static int32 RebuiltBoneCount(const FPVLODData& InTierLODZero, const FPVBoneBuilderParams& InParams)
	{
		FManagedArrayCollection OriginalSkeleton;
		if (!FPVBoneBuilder::RecreateOriginalSkeleton(InTierLODZero.GetSkeletonCollection(), OriginalSkeleton))
		{
			return INDEX_NONE;
		}

		if (!FPVBoneBuilder::CreateBones(OriginalSkeleton, InParams))
		{
			return INDEX_NONE;
		}

		return NumBones(OriginalSkeleton);
	}

	// Tiers is private, so the tests write it through reflection.
	static void SetTiers(UPVLODTierSplitterSettings& OutSettings, TArray<FPVLODTier>&& InTiers)
	{
		for (int32 TierIndex = 0; TierIndex < InTiers.Num(); ++TierIndex)
		{
			InTiers[TierIndex].TierName = PV::Pins::MakeTierPinLabel(TierIndex);
		}

		const FArrayProperty* Property = CastFieldChecked<FArrayProperty>(
			UPVLODTierSplitterSettings::StaticClass()->FindPropertyByName("Tiers"));
		*Property->ContainerPtrToValuePtr<TArray<FPVLODTier>>(&OutSettings) = MoveTemp(InTiers);
	}

	static FPVLODTier MakeRangeTier(const int32 InFirstLOD, const int32 InLastLOD)
	{
		FPVLODTier Tier;
		Tier.TierName = "Range Tier";
		Tier.SelectionMode = EPVLODTierSelectionMode::Range;
		Tier.FirstLOD = InFirstLOD;
		Tier.LastLOD = InLastLOD;

		return Tier;
	}

	static FPVLODTier MakeExplicitTier(TArray<int32>&& InLODIndices)
	{
		FPVLODTier Tier;
		Tier.TierName = "Explicit Tier";
		Tier.SelectionMode = EPVLODTierSelectionMode::Explicit;
		Tier.LODIndices = MoveTemp(InLODIndices);

		return Tier;
	}

	static FPVLODTier WithBoneSettings(FPVLODTier InTier, const bool bInReuseIncomingBones, const FPVBoneBuilderParams& InBoneParams)
	{
		InTier.bReuseIncomingBones = bInReuseIncomingBones;
		InTier.BoneParams = InBoneParams;

		return InTier;
	}

	static TUniquePtr<FPCGContext> RunSplitter(const UPCGData* InSource, TArray<FPVLODTier>&& InTiers)
	{
		PCGTestsCommon::FTestData TestData;
		UPVLODTierSplitterSettings* Settings = PCGTestsCommon::GenerateSettings<UPVLODTierSplitterSettings>(TestData);

		SetTiers(*Settings, MoveTemp(InTiers));

		if (InSource != nullptr)
		{
			FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
			Input.Pin = PCGPinConstants::DefaultInputLabel;
			Input.Data = InSource;
		}

		const FPCGElementPtr Element = TestData.Settings->GetElement();

		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		while (!Element->Execute(Context.Get())) {}

		return Context;
	}

	static const UPVMeshData* FindTierOutput(const FPCGContext& InContext, const int32 InTierIndex)
	{
		const FName PinLabel = PV::Pins::MakeTierPinLabel(InTierIndex);
		for (const FPCGTaggedData& Output : InContext.OutputData.TaggedData)
		{
			if (Output.Pin == PinLabel)
			{
				return Cast<UPVMeshData>(Output.Data.Get());
			}
		}

		return nullptr;
	}

	static int32 CountOutputsOnTierPin(const FPCGContext& InContext, const int32 InTierIndex)
	{
		const FName PinLabel = PV::Pins::MakeTierPinLabel(InTierIndex);

		int32 NumOutputs = 0;
		for (const FPCGTaggedData& Output : InContext.OutputData.TaggedData)
		{
			NumOutputs += Output.Pin == PinLabel ? 1 : 0;
		}

		return NumOutputs;
	}
}

PV_LOD_SPLITTER_TEST(SpecTiersEachEmitTheirOwnChainOnTheirOwnPin)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);
	UTEST_EQUAL("Source chain LOD count", Source->NumLODs(), SourceLODCount);

	TArray<FPVLODTier> Tiers = {
		MakeRangeTier(0, 0),
		MakeRangeTier(0, 3),
		MakeRangeTier(1, 4),
		MakeExplicitTier({0, 2, 4})
	};

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, MoveTemp(Tiers));
	UTEST_EQUAL("One output per tier", Context->OutputData.TaggedData.Num(), 4);

	const TArray<TArray<int32>> ExpectedSourceIndices = {
		{0},
		{0, 1, 2, 3},
		{1, 2, 3, 4},
		{0, 2, 4}
	};

	for (int32 TierIndex = 0; TierIndex < ExpectedSourceIndices.Num(); ++TierIndex)
	{
		const UPVMeshData* Tier = FindTierOutput(*Context, TierIndex);
		UTEST_NOT_NULL("Tier emitted on its own pin", Tier);
		UTEST_EQUAL("Tier LOD count", Tier->NumLODs(), ExpectedSourceIndices[TierIndex].Num());

		for (int32 LODIndex = 0; LODIndex < Tier->NumLODs(); ++LODIndex)
		{
			CheckLODMatchesSource(*this, Tier->GetLOD(LODIndex), Source->GetLOD(ExpectedSourceIndices[TierIndex][LODIndex]),
				FString::Printf(TEXT("Tier %d LOD %d"), TierIndex + 1, LODIndex));
		}
	}

	return true;
}

PV_LOD_SPLITTER_TEST(GappedSelectionIsReindexedFromZero)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);
	UTEST_EQUAL("Source chain LOD count", Source->NumLODs(), SourceLODCount);

	for (int32 LODIndex = 1; LODIndex < Source->NumLODs(); ++LODIndex)
	{
		UTEST_TRUE("Every source LOD is distinguishable from the one before it",
			LODsAreDistinguishable(Source->GetLOD(LODIndex), Source->GetLOD(LODIndex - 1)));
	}
	UTEST_TRUE("Source LODs 1 and 3 are distinguishable", LODsAreDistinguishable(Source->GetLOD(1), Source->GetLOD(3)));

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, {MakeExplicitTier({1, 3})});

	const UPVMeshData* Tier = FindTierOutput(*Context, 0);
	UTEST_NOT_NULL("The tier emitted", Tier);

	UTEST_EQUAL("The tier carries only the LODs it selected", Tier->NumLODs(), 2);
	CheckLODMatchesSource(*this, Tier->GetLOD(0), Source->GetLOD(1), TEXT("The tier's LOD 0"));
	CheckLODMatchesSource(*this, Tier->GetLOD(1), Source->GetLOD(3), TEXT("The tier's LOD 1"));

	UTEST_FALSE("The tier's LOD 0 is not the incoming chain's LOD 0",
		Tier->GetLOD(0).MeshedPoints == Source->GetLOD(0).MeshedPoints);
	UTEST_FALSE("The tier's LOD 1 is not the incoming chain's LOD 2",
		Tier->GetLOD(1).MeshedPoints == Source->GetLOD(2).MeshedPoints);

	return true;
}

PV_LOD_SPLITTER_TEST(TierOutputsAreIndependentDeepCopies)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, {MakeRangeTier(0, 0), MakeRangeTier(0, 1)});

	const UPVMeshData* Nanite = FindTierOutput(*Context, 0);
	const UPVMeshData* Desktop = FindTierOutput(*Context, 1);
	UTEST_NOT_NULL("The first tier emitted", Nanite);
	UTEST_NOT_NULL("The second tier emitted", Desktop);
	UTEST_EQUAL("The first tier's LOD count", Nanite->NumLODs(), 1);
	UTEST_EQUAL("The second tier's LOD count", Desktop->NumLODs(), 2);

	const TArray<const UPVMeshData*> Emitted = {Nanite, Desktop};
	for (const UPVMeshData* Tier : Emitted)
	{
		for (int32 LODIndex = 0; LODIndex < Tier->NumLODs(); ++LODIndex)
		{
			const FPVLODData& LOD = Tier->GetLOD(LODIndex);
			UTEST_FALSE("An emitted LOD's skeleton is held by nothing else", LOD.IsSkeletonShared());
			UTEST_FALSE("An emitted LOD's mesh is held by nothing else", LOD.IsMeshShared());
		}
	}

	UTEST_NOT_EQUAL("The two tiers' copies of source LOD 0 are different skeletons",
		Nanite->GetLOD(0).Skeleton.Get(), Desktop->GetLOD(0).Skeleton.Get());
	UTEST_NOT_EQUAL("The two tiers' copies of source LOD 0 are different meshes",
		Nanite->GetLOD(0).Mesh.Get(), Desktop->GetLOD(0).Mesh.Get());
	UTEST_NOT_EQUAL("A tier's skeleton is not the source's", Nanite->GetLOD(0).Skeleton.Get(), Source->GetLOD(0).Skeleton.Get());
	UTEST_NOT_EQUAL("A tier's mesh is not the source's", Nanite->GetLOD(0).Mesh.Get(), Source->GetLOD(0).Mesh.Get());
	UTEST_NOT_EQUAL("A tier's collection is not the source's", &Nanite->GetCollection(), &Source->GetCollection());
	UTEST_NOT_EQUAL("The two tiers' collections differ", &Nanite->GetCollection(), &Desktop->GetCollection());

	const int32 SourcePointCount = NumPoints(Source->GetLOD(0));
	const int32 DesktopPointCount = NumPoints(Desktop->GetLOD(0));
	UTEST_TRUE("Source LOD 0 carries points", SourcePointCount > 0);

	Nanite->GetLOD(0).Skeleton->AddElements(1, PV::GroupNames::PointGroup);

	UTEST_EQUAL("Writing to one tier leaves the incoming chain alone", NumPoints(Source->GetLOD(0)), SourcePointCount);
	UTEST_EQUAL("Writing to one tier leaves the other tier alone", NumPoints(Desktop->GetLOD(0)), DesktopPointCount);
	UTEST_EQUAL("The write did land on the tier that was written to", NumPoints(Nanite->GetLOD(0)), SourcePointCount + 1);

	return true;
}

PV_LOD_SPLITTER_TEST(MeshedPointsAreCarriedWithTheLODTheyDescribe)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	for (int32 LODIndex = 1; LODIndex < Source->NumLODs(); ++LODIndex)
	{
		UTEST_FALSE("No two source LODs carry the same meshed point mask",
			Source->GetLOD(LODIndex).MeshedPoints == Source->GetLOD(LODIndex - 1).MeshedPoints);
		UTEST_TRUE("A source LOD's mask covers its skeleton's points", Source->GetLOD(LODIndex).HasMeshedPointsMask());
	}

	const TArray<int32> SelectedIndices = {0, 2, 4};
	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, {MakeExplicitTier(TArray<int32>(SelectedIndices))});

	const UPVMeshData* Tier = FindTierOutput(*Context, 0);
	UTEST_NOT_NULL("The tier emitted", Tier);
	UTEST_EQUAL("The tier's LOD count", Tier->NumLODs(), SelectedIndices.Num());

	for (int32 LODIndex = 0; LODIndex < Tier->NumLODs(); ++LODIndex)
	{
		const FPVLODData& EmittedLOD = Tier->GetLOD(LODIndex);
		const FPVLODData& SourceLOD = Source->GetLOD(SelectedIndices[LODIndex]);

		UTEST_TRUE("The emitted mask is the source LOD's", EmittedLOD.MeshedPoints == SourceLOD.MeshedPoints);
		UTEST_TRUE("The emitted mask still covers the skeleton it came with", EmittedLOD.HasMeshedPointsMask());
	}

	return true;
}

PV_LOD_SPLITTER_TEST(TierSelectingNothingIsSkippedWithoutStoppingTheOthers)
{
	using namespace PVLODTierSplitterTests;

	AddExpectedErrorPlain(TEXT("selects none of the incoming chain's"));

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	TArray<FPVLODTier> Tiers = {
		MakeExplicitTier({SourceLODCount, SourceLODCount + 4}),
		MakeExplicitTier({0, SourceLODCount + 2, 2}),
		MakeRangeTier(0, 0)
	};

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, MoveTemp(Tiers));

	UTEST_EQUAL("The wholly out of range tier emits nothing", CountOutputsOnTierPin(*Context, 0), 0);
	UTEST_EQUAL("Only the two tiers with survivors emitted", Context->OutputData.TaggedData.Num(), 2);

	const UPVMeshData* Partial = FindTierOutput(*Context, 1);
	UTEST_NOT_NULL("A tier with a surviving index still emits", Partial);
	UTEST_EQUAL("Only the survivors were taken", Partial->NumLODs(), 2);
	CheckLODMatchesSource(*this, Partial->GetLOD(0), Source->GetLOD(0), TEXT("Tier 2 LOD 0"));
	CheckLODMatchesSource(*this, Partial->GetLOD(1), Source->GetLOD(2), TEXT("Tier 2 LOD 1"));

	const UPVMeshData* Nanite = FindTierOutput(*Context, 2);
	UTEST_NOT_NULL("A tier after the empty one still emits", Nanite);
	UTEST_EQUAL("It carries what it asked for", Nanite->NumLODs(), 1);
	CheckLODMatchesSource(*this, Nanite->GetLOD(0), Source->GetLOD(0), TEXT("Tier 3 LOD 0"));

	return true;
}

PV_LOD_SPLITTER_TEST(FoliageSurvivesATierSplit)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/true);
	UTEST_NOT_NULL("Source chain built", Source);

	for (int32 LODIndex = 0; LODIndex < Source->NumLODs(); ++LODIndex)
	{
		UTEST_TRUE("A source LOD carries the foliage it was seeded with",
			GetFoliageIds(Source->GetLOD(LODIndex)) == GetSourceFoliageIds(LODIndex));
	}

	const TArray<TArray<int32>> SelectionsPerTier = {
		{1, 2, 3, 4},
		{0, 2, 4}
	};

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, {MakeRangeTier(1, 4), MakeExplicitTier({0, 2, 4})});

	for (int32 TierIndex = 0; TierIndex < SelectionsPerTier.Num(); ++TierIndex)
	{
		const TArray<int32>& Selection = SelectionsPerTier[TierIndex];

		const UPVMeshData* Tier = FindTierOutput(*Context, TierIndex);
		UTEST_NOT_NULL("The tier emitted", Tier);
		UTEST_EQUAL("The tier's LOD count", Tier->NumLODs(), Selection.Num());

		for (int32 LODIndex = 0; LODIndex < Tier->NumLODs(); ++LODIndex)
		{
			const TArray<int32> Ids = GetFoliageIds(Tier->GetLOD(LODIndex));

			UTEST_TRUE("The emitted LOD carries its source LOD's foliage, in order",
				Ids == GetSourceFoliageIds(Selection[LODIndex]));
		}
	}

	return true;
}

PV_LOD_SPLITTER_TEST(BonesAreInheritedByATierStartingAtTheChainsLODZero)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	const int32 IncomingBoneCount = NumBones(Source->GetCollection());
	UTEST_TRUE("The incoming chain carries bones to inherit", IncomingBoneCount > 0);

	const int32 RebuiltCount = RebuiltBoneCount(Source->GetLOD(0), MakeSplitterBoneParams());
	UTEST_TRUE("The tier's bone params really do change the bone count", RebuiltCount > 0 && RebuiltCount != IncomingBoneCount);

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source,
		{WithBoneSettings(MakeRangeTier(0, 3), /*bInReuseIncomingBones=*/true, MakeSplitterBoneParams())});

	const UPVMeshData* Tier = FindTierOutput(*Context, 0);
	UTEST_NOT_NULL("The tier emitted", Tier);
	UTEST_EQUAL("The tier's LOD count", Tier->NumLODs(), 4);

	UTEST_EQUAL("A tier whose LOD 0 is the chain's inherits the incoming bones", NumBones(Tier->GetCollection()), IncomingBoneCount);
	UTEST_NOT_EQUAL("The inherited bones are not the ones the tier's params would have built",
		NumBones(Tier->GetCollection()), RebuiltCount);

	UTEST_NOT_EQUAL("The tier's collection is its own object", &Tier->GetCollection(), &Source->GetCollection());
	UTEST_TRUE("The inherited bones match the incoming ones", Tier->GetCollection() == Source->GetCollection());

	return true;
}

PV_LOD_SPLITTER_TEST(BonesAreRebuiltForATierStartingPastLODZero)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	const int32 IncomingBoneCount = NumBones(Source->GetCollection());
	UTEST_TRUE("The incoming chain carries bones", IncomingBoneCount > 0);

	const int32 RebuiltCount = RebuiltBoneCount(Source->GetLOD(2), MakeSplitterBoneParams());
	UTEST_TRUE("The rebuilt bone set is not empty", RebuiltCount > 0);
	UTEST_NOT_EQUAL("The rebuilt bone set differs from the incoming one", RebuiltCount, IncomingBoneCount);

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source,
		{WithBoneSettings(MakeExplicitTier({2, 3}), /*bInReuseIncomingBones=*/true, MakeSplitterBoneParams())});

	const UPVMeshData* Tier = FindTierOutput(*Context, 0);
	UTEST_NOT_NULL("The tier emitted", Tier);
	UTEST_EQUAL("The tier's LOD count", Tier->NumLODs(), 2);
	CheckLODMatchesSource(*this, Tier->GetLOD(0), Source->GetLOD(2), TEXT("The tier's LOD 0"));

	UTEST_NOT_EQUAL("The tier's collection is its own object", &Tier->GetCollection(), &Source->GetCollection());
	UTEST_EQUAL("A tier starting past LOD 0 builds its bones with its own params",
		NumBones(Tier->GetCollection()), RebuiltCount);
	UTEST_NOT_EQUAL("It did not inherit the incoming bones", NumBones(Tier->GetCollection()), IncomingBoneCount);

	return true;
}

PV_LOD_SPLITTER_TEST(TurningOffReuseRebuildsATierStartingAtLODZero)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	const int32 IncomingBoneCount = NumBones(Source->GetCollection());
	UTEST_TRUE("The incoming chain carries bones to inherit", IncomingBoneCount > 0);

	const int32 RebuiltCount = RebuiltBoneCount(Source->GetLOD(0), MakeSplitterBoneParams());
	UTEST_TRUE("The rebuilt bone set is not empty", RebuiltCount > 0);
	UTEST_NOT_EQUAL("The rebuilt bone set differs from the incoming one", RebuiltCount, IncomingBoneCount);

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source,
		{WithBoneSettings(MakeRangeTier(0, 3), /*bInReuseIncomingBones=*/false, MakeSplitterBoneParams())});

	const UPVMeshData* Tier = FindTierOutput(*Context, 0);
	UTEST_NOT_NULL("The tier emitted", Tier);
	UTEST_EQUAL("The tier's LOD count", Tier->NumLODs(), 4);

	UTEST_EQUAL("Reuse turned off makes even a tier starting at LOD 0 honour its own params",
		NumBones(Tier->GetCollection()), RebuiltCount);
	UTEST_NOT_EQUAL("It did not inherit the incoming bones", NumBones(Tier->GetCollection()), IncomingBoneCount);

	return true;
}

PV_LOD_SPLITTER_TEST(TierRebuildsWhenTheChainCarriesNoBonesToInherit)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/false, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);
	UTEST_EQUAL("The incoming chain carries no bones", NumBones(Source->GetCollection()), 0);

	const int32 RebuiltCount = RebuiltBoneCount(Source->GetLOD(0), MakeSplitterBoneParams());
	UTEST_TRUE("A bone set can be built from this chain at all", RebuiltCount > 0);

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source,
		{WithBoneSettings(MakeRangeTier(0, 3), /*bInReuseIncomingBones=*/true, MakeSplitterBoneParams())});

	const UPVMeshData* Tier = FindTierOutput(*Context, 0);
	UTEST_NOT_NULL("The tier emitted", Tier);
	UTEST_EQUAL("The tier's LOD count", Tier->NumLODs(), 4);

	UTEST_EQUAL("A tier with nothing to inherit builds its own bones", NumBones(Tier->GetCollection()), RebuiltCount);

	return true;
}

PV_LOD_SPLITTER_TEST(TiersInOneRunHonourTheirOwnBoneParams)
{
	using namespace PVLODTierSplitterTests;

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	constexpr FPVBoneBuilderParams UnreducedParams;
	const FPVBoneBuilderParams ReducedParams = MakeSplitterBoneParams();

	const int32 UnreducedCount = RebuiltBoneCount(Source->GetLOD(0), UnreducedParams);
	const int32 ReducedCount = RebuiltBoneCount(Source->GetLOD(0), ReducedParams);
	UTEST_TRUE("Both bone sets are buildable", UnreducedCount > 0 && ReducedCount > 0);
	UTEST_NOT_EQUAL("The two params really do build different bone sets", UnreducedCount, ReducedCount);

	TArray<FPVLODTier> Tiers = {
		WithBoneSettings(MakeRangeTier(0, 3), /*bInReuseIncomingBones=*/false, UnreducedParams),
		WithBoneSettings(MakeRangeTier(0, 3), /*bInReuseIncomingBones=*/false, ReducedParams)
	};

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, MoveTemp(Tiers));

	const UPVMeshData* Unreduced = FindTierOutput(*Context, 0);
	const UPVMeshData* Reduced = FindTierOutput(*Context, 1);
	UTEST_NOT_NULL("The first tier emitted", Unreduced);
	UTEST_NOT_NULL("The second tier emitted", Reduced);

	UTEST_EQUAL("The first tier built its bones with its own params", NumBones(Unreduced->GetCollection()), UnreducedCount);
	UTEST_EQUAL("The second tier built its bones with its own params", NumBones(Reduced->GetCollection()), ReducedCount);

	return true;
}

PV_LOD_SPLITTER_TEST(EveryTierGetsOneVisiblePinNamedAfterIt)
{
	using namespace PVLODTierSplitterTests;

	PCGTestsCommon::FTestData TestData;
	UPVLODTierSplitterSettings* Settings = PCGTestsCommon::GenerateSettings<UPVLODTierSplitterSettings>(TestData);
	UTEST_NOT_NULL("Settings created", Settings);

	TArray<FPVLODTier> Tiers = {
		MakeRangeTier(0, 0),
		MakeRangeTier(0, 3),
		MakeRangeTier(1, 4)
	};
	Tiers[0].TierName = "Nanite";
	Tiers[1].TierName = "Desktop";
	Tiers[2].TierName = "Mobile";

	const FArrayProperty* Property = CastFieldChecked<FArrayProperty>(
		UPVLODTierSplitterSettings::StaticClass()->FindPropertyByName("Tiers"));
	*Property->ContainerPtrToValuePtr<TArray<FPVLODTier>>(Settings) = MoveTemp(Tiers);

	const TArray<FPCGPinProperties> Pins = Settings->AllOutputPinProperties();

	UTEST_EQUAL("One pin per authored tier", Pins.Num(), 3);

	const TArray<FName> ExpectedLabels = {"Nanite", "Desktop", "Mobile"};
	for (int32 PinIndex = 0; PinIndex < Pins.Num(); ++PinIndex)
	{
		const FPCGPinProperties& Pin = Pins[PinIndex];
		const FString What = FString::Printf(TEXT("Pin %d"), PinIndex + 1);

		UTEST_EQUAL(*(What + TEXT(" is labelled after its tier")), Pin.Label, ExpectedLabels[PinIndex]);
		UTEST_FALSE(What + TEXT(" is visible"), Pin.bInvisiblePin);

		UTEST_FALSE(What + TEXT(" carries a single data"), Pin.bAllowMultipleData);
	}

	return true;
}

PV_LOD_SPLITTER_TEST(TiersSharingANameGetDistinctPins)
{
	using namespace PVLODTierSplitterTests;

	PCGTestsCommon::FTestData TestData;
	UPVLODTierSplitterSettings* Settings = PCGTestsCommon::GenerateSettings<UPVLODTierSplitterSettings>(TestData);
	UTEST_NOT_NULL("Settings created", Settings);

	TArray<FPVLODTier> Tiers = {MakeRangeTier(0, 0), MakeRangeTier(0, 3), MakeRangeTier(1, 4)};
	Tiers[0].TierName = "Desktop";
	Tiers[1].TierName = "Desktop";
	Tiers[2].TierName = "Desktop";

	const FArrayProperty* Property = CastFieldChecked<FArrayProperty>(
		UPVLODTierSplitterSettings::StaticClass()->FindPropertyByName("Tiers"));
	*Property->ContainerPtrToValuePtr<TArray<FPVLODTier>>(Settings) = MoveTemp(Tiers);

	const TArray<FPCGPinProperties> Pins = Settings->AllOutputPinProperties();
	UTEST_EQUAL("One pin per authored tier", Pins.Num(), 3);

	TSet<FName> Labels;
	for (const FPCGPinProperties& Pin : Pins)
	{
		bool bAlreadyPresent = false;
		Labels.Add(Pin.Label, &bAlreadyPresent);
		UTEST_FALSE("No two tiers share a pin label", bAlreadyPresent);
	}

	UTEST_EQUAL("The first keeps the authored name", Pins[0].Label, FName("Desktop"));

	return true;
}

PV_LOD_SPLITTER_TEST(ASuffixedLabelSkipsAnAuthoredNameThatAlreadyTookIt)
{
	using namespace PVLODTierSplitterTests;

	const FArrayProperty* Property = CastFieldChecked<FArrayProperty>(
		UPVLODTierSplitterSettings::StaticClass()->FindPropertyByName("Tiers"));

	{
		PCGTestsCommon::FTestData TestData;
		UPVLODTierSplitterSettings* Settings = PCGTestsCommon::GenerateSettings<UPVLODTierSplitterSettings>(TestData);
		UTEST_NOT_NULL("Settings created", Settings);

		TArray<FPVLODTier> Tiers = {MakeRangeTier(0, 0), MakeRangeTier(0, 3), MakeRangeTier(1, 4)};
		Tiers[0].TierName = "Desktop";
		Tiers[1].TierName = "Desktop 2";
		Tiers[2].TierName = "Desktop";
		*Property->ContainerPtrToValuePtr<TArray<FPVLODTier>>(Settings) = MoveTemp(Tiers);

		const TArray<FPCGPinProperties> Pins = Settings->AllOutputPinProperties();
		UTEST_EQUAL("One pin per authored tier", Pins.Num(), 3);
		UTEST_EQUAL("The first keeps the authored name", Pins[0].Label, FName("Desktop"));
		UTEST_EQUAL("The second keeps the name it authored", Pins[1].Label, FName("Desktop 2"));
		UTEST_EQUAL("The third steps past the taken suffix", Pins[2].Label, FName("Desktop 3"));
	}

	{
		PCGTestsCommon::FTestData TestData;
		UPVLODTierSplitterSettings* Settings = PCGTestsCommon::GenerateSettings<UPVLODTierSplitterSettings>(TestData);
		UTEST_NOT_NULL("Settings created", Settings);

		TArray<FPVLODTier> Tiers = {MakeRangeTier(0, 0), MakeRangeTier(0, 3)};
		Tiers[0].TierName = PV::Pins::MakeTierPinLabel(1);
		Tiers[1].TierName = NAME_None;
		*Property->ContainerPtrToValuePtr<TArray<FPVLODTier>>(Settings) = MoveTemp(Tiers);

		const TArray<FPCGPinProperties> Pins = Settings->AllOutputPinProperties();
		UTEST_EQUAL("One pin per authored tier", Pins.Num(), 2);
		UTEST_EQUAL("The named tier keeps what it authored", Pins[0].Label, PV::Pins::MakeTierPinLabel(1));
		UTEST_NOT_EQUAL("The unnamed tier does not take it as well", Pins[1].Label, Pins[0].Label);
	}

	return true;
}

PV_LOD_SPLITTER_TEST(UnusableInputIsRejectedWithoutEmitting)
{
	using namespace PVLODTierSplitterTests;

	AddExpectedErrorPlain(TEXT("Invalid input data"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("carries no LODs"));

	const TUniquePtr<FPCGContext> NoInput = RunSplitter(nullptr, {MakeRangeTier(0, 0)});
	UTEST_TRUE("A node with nothing connected emits nothing", NoInput->OutputData.TaggedData.IsEmpty());

	const TUniquePtr<FPCGContext> WrongType = RunSplitter(NewObject<UPCGParamData>(), {MakeRangeTier(0, 0)});
	UTEST_TRUE("A node given something other than a mesh emits nothing", WrongType->OutputData.TaggedData.IsEmpty());

	const UPVMeshData* NoLODs = NewObject<UPVMeshData>();
	UTEST_EQUAL("The empty chain really carries no LODs", NoLODs->NumLODs(), 0);

	const TUniquePtr<FPCGContext> Empty = RunSplitter(NoLODs, {MakeRangeTier(0, 0)});
	UTEST_TRUE("A chain with no LODs emits nothing", Empty->OutputData.TaggedData.IsEmpty());

	return true;
}

PV_LOD_SPLITTER_TEST(NoTiersConfiguredIsRejected)
{
	using namespace PVLODTierSplitterTests;

	AddExpectedErrorPlain(TEXT("Configure at least one tier"));

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, {});
	UTEST_TRUE("A node with no tiers emits nothing", Context->OutputData.TaggedData.IsEmpty());

	return true;
}

PV_LOD_SPLITTER_TEST(NoTierEmittingIsReportedRatherThanSilent)
{
	using namespace PVLODTierSplitterTests;

	AddExpectedErrorPlain(TEXT("selects none of the incoming"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("No tier emitted a mesh"));

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	const TUniquePtr<FPCGContext> Context =
		RunSplitter(Source, {MakeRangeTier(SourceLODCount, SourceLODCount), MakeRangeTier(SourceLODCount + 1, SourceLODCount + 1)});
	UTEST_TRUE("Every tier selecting nothing emits nothing", Context->OutputData.TaggedData.IsEmpty());

	return true;
}

PV_LOD_SPLITTER_TEST(TiersBeyondThePinCapAreIgnoredWithAWarning)
{
	using namespace PVLODTierSplitterTests;

	AddExpectedErrorPlain(TEXT("have an output pin"));

	const UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	TArray<FPVLODTier> Tiers;
	Tiers.Reserve(PV::Pins::MaxTierPins + 1);
	for (int32 TierIndex = 0; TierIndex <= PV::Pins::MaxTierPins; ++TierIndex)
	{
		Tiers.Add(MakeRangeTier(0, 0));
	}

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, MoveTemp(Tiers));

	UTEST_EQUAL("Only the tiers with a pin emitted", Context->OutputData.TaggedData.Num(), PV::Pins::MaxTierPins);
	UTEST_EQUAL("The last tier with a pin still emits", CountOutputsOnTierPin(*Context, PV::Pins::MaxTierPins - 1), 1);
	UTEST_EQUAL("The tier past the cap does not", CountOutputsOnTierPin(*Context, PV::Pins::MaxTierPins), 0);

	return true;
}

PV_LOD_SPLITTER_TEST(ManagedResourcesAreForwardedToEveryTier)
{
	using namespace PVLODTierSplitterTests;

	UPVMeshData* Source = MakeSourceChain(/*bInCreateBones=*/true, /*bInAddFoliage=*/false);
	UTEST_NOT_NULL("Source chain built", Source);

	const UMaterial* Resource = UMaterial::GetDefaultMaterial(MD_Surface);
	UTEST_NOT_NULL("A resource to forward", Resource);

	const int32 IncomingResourceCount = Source->GetManagedResources().Num();
	Source->AddManagedResource(Resource);
	UTEST_EQUAL("The incoming chain took the resource", Source->GetManagedResources().Num(), IncomingResourceCount + 1);

	const TUniquePtr<FPCGContext> Context = RunSplitter(Source, {MakeRangeTier(0, 0), MakeRangeTier(1, 4)});

	for (int32 TierIndex = 0; TierIndex < 2; ++TierIndex)
	{
		const UPVMeshData* Tier = FindTierOutput(*Context, TierIndex);
		UTEST_NOT_NULL("The tier emitted", Tier);
		UTEST_EQUAL("The tier carries as many managed resources as the chain it came from",
			Tier->GetManagedResources().Num(), IncomingResourceCount + 1);
		UTEST_TRUE("The forwarded resource is among them", Tier->GetManagedResources().Contains(Resource));
	}

	return true;
}

#undef PV_LOD_SPLITTER_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
