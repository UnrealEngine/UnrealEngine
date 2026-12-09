// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "PCGContext.h"

#include "DataTypes/PVLODData.h"
#include "DataTypes/PVMeshData.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBoneFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Implementations/PVBoneBuilder.h"

#include "Nodes/PVBoneBuilderSettings.h"

#include "Tests/PVLODTestFixtures.h"
#include "Tests/PVTestsCommon.h"

#include "UObject/UnrealType.h"

#define PV_BONE_FACADE_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(BoneFacade, TestName)

namespace PVBoneFacadeTests
{
	using namespace PVTestFixtures;
	using namespace PVTestsCommon;
	using PV::Facades::FBoneFacade;
	using PV::Facades::FBoneNode;

	// AbsolutePosition round trips through the Bones group as an FVector3f, so it comes back narrowed.
	constexpr double PositionTolerance = 0.01;

	static int32 NumBoneElements(const FManagedArrayCollection& InCollection)
	{
		return InCollection.NumElements(PV::GroupNames::BonesGroup);
	}

	static TArray<PV::Facades::FBoneNode> MakeBones(const int32 InNumBones, const int32 InPointIndexBase)
	{
		TArray<PV::Facades::FBoneNode> Bones;
		Bones.Reserve(InNumBones);

		for (int32 BoneIndex = 0; BoneIndex < InNumBones; ++BoneIndex)
		{
			PV::Facades::FBoneNode& Bone = Bones.AddDefaulted_GetRef();
			Bone.BoneName = BoneIndex == 0 ? FName("Root") : FName(*FString::Printf(TEXT("Bone_%i"), BoneIndex));
			Bone.BoneIndex = BoneIndex;
			Bone.ParentBoneIndex = BoneIndex == 0 ? INDEX_NONE : BoneIndex - 1;
			Bone.PointIndex = InPointIndexBase + BoneIndex;
			Bone.BranchIndex = BoneIndex % 2;
			Bone.NjordPixelID = static_cast<float>(InPointIndexBase + BoneIndex);

			Bone.AbsolutePosition = FVector(InPointIndexBase, BoneIndex * 3.0, BoneIndex * 10.0);
			Bone.BoneTransform = FTransform(FQuat(FVector::UpVector, BoneIndex * 0.1),
				FVector(BoneIndex * 1.0, 0.0, BoneIndex == 0 ? 0.0 : 10.0));
		}

		return Bones;
	}

	static void CheckBonesMatch(FAutomationTestBase& InTest, TConstArrayView<PV::Facades::FBoneNode> InActual, TConstArrayView<PV::Facades::FBoneNode> InExpected,
	                            const FString& InWhat)
	{
		InTest.TestEqual(InWhat + TEXT(" bone count"), InActual.Num(), InExpected.Num());
		if (InActual.Num() != InExpected.Num())
		{
			return;
		}

		for (int32 BoneIndex = 0; BoneIndex < InExpected.Num(); ++BoneIndex)
		{
			const FString What = FString::Printf(TEXT("%s bone %d"), *InWhat, BoneIndex);
			InTest.TestEqual(What + TEXT(" name"), InActual[BoneIndex].BoneName.ToString(), InExpected[BoneIndex].BoneName.ToString());
			InTest.TestEqual(What + TEXT(" index"), InActual[BoneIndex].BoneIndex, InExpected[BoneIndex].BoneIndex);
			InTest.TestEqual(What + TEXT(" parent index"), InActual[BoneIndex].ParentBoneIndex, InExpected[BoneIndex].ParentBoneIndex);
			InTest.TestEqual(What + TEXT(" point index"), InActual[BoneIndex].PointIndex, InExpected[BoneIndex].PointIndex);
			InTest.TestEqual(What + TEXT(" branch index"), InActual[BoneIndex].BranchIndex, InExpected[BoneIndex].BranchIndex);
			InTest.TestEqual(What + TEXT(" njord pixel id"), InActual[BoneIndex].NjordPixelID, InExpected[BoneIndex].NjordPixelID);

			InTest.TestTrue(What + TEXT(" bone transform"),
				InActual[BoneIndex].BoneTransform.Equals(InExpected[BoneIndex].BoneTransform, PositionTolerance));
			InTest.TestTrue(What + TEXT(" absolute position"),
				InActual[BoneIndex].AbsolutePosition.Equals(InExpected[BoneIndex].AbsolutePosition, PositionTolerance));
		}
	}

	static bool MakeBoneSkeleton(FManagedArrayCollection& OutOriginalSkeleton)
	{
		FManagedArrayCollection BaseSkeleton;
		if (!BuildBase(MakeParams(), BaseSkeleton))
		{
			return false;
		}

		return FPVBoneBuilder::RecreateOriginalSkeleton(BaseSkeleton, OutOriginalSkeleton);
	}

	constexpr int32 NodeInputLODCount = 2;

	constexpr float NodeReductionStrength = 0.5f;

	static FPVBoneBuilderParams MakeNodeBoneParams()
	{
		FPVBoneBuilderParams Params;
		Params.ReductionStrength = NodeReductionStrength;

		return Params;
	}

	static UPVMeshData* MakeNodeInput(const bool bInCreateBones)
	{
		TArray<FPVLODData> LODs;
		if (!GenerateChain(MakeParams(), {MakeLODParams(0.0f, 0.0f), MakeLODParams(0.05f, 0.5f)}, LODs)
			|| LODs.Num() != NodeInputLODCount)
		{
			return nullptr;
		}

		UPVMeshData* Chain = NewObject<UPVMeshData>();
		Chain->InitializeLODs(MoveTemp(LODs));

		if (bInCreateBones)
		{
			return FPVBoneBuilder::BuildAndSkin(*Chain, FPVBoneBuilderParams()) ? Chain : nullptr;
		}

		FManagedArrayCollection OriginalSkeleton;
		if (!FPVBoneBuilder::RecreateOriginalSkeleton(Chain->GetLOD(0).GetSkeletonCollection(), OriginalSkeleton))
		{
			return nullptr;
		}
		Chain->Initialize(MoveTemp(OriginalSkeleton));

		return Chain;
	}

	static int32 RebuiltBoneCount(const FPVLODData& InLODZero, const FPVBoneBuilderParams& InParams)
	{
		FManagedArrayCollection OriginalSkeleton;
		if (!FPVBoneBuilder::RecreateOriginalSkeleton(InLODZero.GetSkeletonCollection(), OriginalSkeleton))
		{
			return INDEX_NONE;
		}

		return FPVBoneBuilder::CreateBones(OriginalSkeleton, InParams) ? NumBoneElements(OriginalSkeleton) : INDEX_NONE;
	}

	// Both settings are private, so the tests write them through reflection.
	static void SetNodeSettings(UPVBoneBuilderSettings& OutSettings, const bool bInOverwriteExistingBones, const FPVBoneBuilderParams& InBoneParams)
	{
		const FBoolProperty* OverwriteProperty =
			CastFieldChecked<FBoolProperty>(UPVBoneBuilderSettings::StaticClass()->FindPropertyByName("bOverwriteExistingBones"));
		OverwriteProperty->SetPropertyValue_InContainer(&OutSettings, bInOverwriteExistingBones);

		const FStructProperty* BoneParamsProperty =
			CastFieldChecked<FStructProperty>(UPVBoneBuilderSettings::StaticClass()->FindPropertyByName("BoneParams"));
		*BoneParamsProperty->ContainerPtrToValuePtr<FPVBoneBuilderParams>(&OutSettings) = InBoneParams;
	}

	static TUniquePtr<FPCGContext> RunBoneNode(const UPCGData* InSource, const bool bInOverwriteExistingBones, const FPVBoneBuilderParams& InBoneParams)
	{
		PCGTestsCommon::FTestData TestData;
		UPVBoneBuilderSettings* Settings = PCGTestsCommon::GenerateSettings<UPVBoneBuilderSettings>(TestData);

		SetNodeSettings(*Settings, bInOverwriteExistingBones, InBoneParams);

		FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
		Input.Pin = PCGPinConstants::DefaultInputLabel;
		Input.Data = InSource;

		const FPCGElementPtr Element = TestData.Settings->GetElement();

		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		while (!Element->Execute(Context.Get())) {}

		return Context;
	}

	static const UPVMeshData* FindNodeOutput(const FPCGContext& InContext)
	{
		return InContext.OutputData.TaggedData.IsEmpty() ? nullptr : Cast<UPVMeshData>(InContext.OutputData.TaggedData[0].Data.Get());
	}

	static TArray<PV::Facades::FBoneNode> GetBones(const UPVMeshData& InMeshData)
	{
		return FBoneFacade(InMeshData.GetCollection()).GetBoneDataFromCollection();
	}
}

PV_BONE_FACADE_TEST(WritingBonesTwiceReplacesTheGroupRatherThanAppending)
{
	using namespace PVBoneFacadeTests;

	FManagedArrayCollection Collection;
	FBoneFacade::DefineSchema(Collection);

	TArray<PV::Facades::FBoneNode> FirstBones = MakeBones(5, /*InPointIndexBase=*/100);
	FBoneFacade(Collection).SetBoneDataToCollection(FirstBones);

	UTEST_EQUAL("The first write sizes the group to its bone set", NumBoneElements(Collection), FirstBones.Num());
	CheckBonesMatch(*this, FBoneFacade(Collection).GetBoneDataFromCollection(), FirstBones, TEXT("After the first write"));

	TArray<PV::Facades::FBoneNode> SecondBones = MakeBones(3, /*InPointIndexBase=*/200);
	UTEST_TRUE("The second bone set is shorter than the first", SecondBones.Num() < FirstBones.Num());

	FBoneFacade(Collection).SetBoneDataToCollection(SecondBones);

	UTEST_EQUAL("The second write resizes the group to its own bone set", NumBoneElements(Collection), SecondBones.Num());
	CheckBonesMatch(*this, FBoneFacade(Collection).GetBoneDataFromCollection(), SecondBones, TEXT("After the second write"));

	return true;
}

PV_BONE_FACADE_TEST(WritingBonesThroughAReusedFacadeStillReplaces)
{
	using namespace PVBoneFacadeTests;

	FManagedArrayCollection Collection;
	FBoneFacade::DefineSchema(Collection);
	FBoneFacade Facade(Collection);

	TArray<PV::Facades::FBoneNode> FirstBones = MakeBones(4, /*InPointIndexBase=*/10);
	Facade.SetBoneDataToCollection(FirstBones);
	UTEST_EQUAL("The first write sizes the group to its bone set", NumBoneElements(Collection), FirstBones.Num());

	TArray<PV::Facades::FBoneNode> SecondBones = MakeBones(6, /*InPointIndexBase=*/50);
	UTEST_TRUE("The second bone set is longer than the first", SecondBones.Num() > FirstBones.Num());

	Facade.SetBoneDataToCollection(SecondBones);
	UTEST_EQUAL("The second write resizes the group to its own bone set", NumBoneElements(Collection), SecondBones.Num());
	CheckBonesMatch(*this, Facade.GetBoneDataFromCollection(), SecondBones, TEXT("After the second write"));

	TArray<PV::Facades::FBoneNode> ThirdBones = MakeBones(2, /*InPointIndexBase=*/90);
	Facade.SetBoneDataToCollection(ThirdBones);
	UTEST_EQUAL("The third write resizes the group down again", NumBoneElements(Collection), ThirdBones.Num());
	CheckBonesMatch(*this, Facade.GetBoneDataFromCollection(), ThirdBones, TEXT("After the third write"));

	return true;
}

PV_BONE_FACADE_TEST(ReindexedBonesCarryValidParentsAndUniqueNames)
{
	using namespace PVBoneFacadeTests;

	TArray<int32> BoneCountsPerStrength;
	BoneCountsPerStrength.Reserve(ReductionStrengths.Num());

	for (const float ReductionStrength : ReductionStrengths)
	{
		const FString What = FString::Printf(TEXT("Reduction %.2f"), ReductionStrength);

		FManagedArrayCollection OriginalSkeleton;
		UTEST_TRUE(What + TEXT(" original skeleton recreated"), MakeBoneSkeleton(OriginalSkeleton));

		FPVBoneBuilderParams Params;
		Params.ReductionStrength = ReductionStrength;
		UTEST_TRUE(What + TEXT(" bones built"), FPVBoneBuilder::CreateBones(OriginalSkeleton, Params));

		const TArray<PV::Facades::FBoneNode> Bones = FBoneFacade(OriginalSkeleton).GetBoneDataFromCollection();
		UTEST_TRUE(What + TEXT(" produced bones"), Bones.Num() > 0);
		BoneCountsPerStrength.Add(Bones.Num());

		CheckHierarchyIsDenseAndParentFirst(*this, Bones, What);
	}

	UTEST_TRUE("The strengths span a real range of bone counts",
		BoneCountsPerStrength.Last() < BoneCountsPerStrength[0]);

	return true;
}

PV_BONE_FACADE_TEST(RebuildingBonesOnTheSameSkeletonDoesNotAccumulate)
{
	using namespace PVBoneFacadeTests;

	FManagedArrayCollection OriginalSkeleton;
	UTEST_TRUE("Original skeleton recreated", MakeBoneSkeleton(OriginalSkeleton));

	UTEST_TRUE("Bones built", FPVBoneBuilder::CreateBones(OriginalSkeleton, FPVBoneBuilderParams()));
	const TArray<PV::Facades::FBoneNode> FirstBuild = FBoneFacade(OriginalSkeleton).GetBoneDataFromCollection();
	UTEST_TRUE("The first build produced bones", FirstBuild.Num() > 0);

	UTEST_TRUE("Bones rebuilt", FPVBoneBuilder::CreateBones(OriginalSkeleton, FPVBoneBuilderParams()));

	CheckBonesMatch(*this, FBoneFacade(OriginalSkeleton).GetBoneDataFromCollection(), FirstBuild, TEXT("After the rebuild"));

	FPVBoneBuilderParams ReducedParams;
	ReducedParams.ReductionStrength = 0.5f;
	UTEST_TRUE("Bones rebuilt with different params", FPVBoneBuilder::CreateBones(OriginalSkeleton, ReducedParams));

	const TArray<PV::Facades::FBoneNode> ReducedBuild = FBoneFacade(OriginalSkeleton).GetBoneDataFromCollection();
	UTEST_TRUE("The reduced build is smaller", ReducedBuild.Num() < FirstBuild.Num());

	UTEST_TRUE("So the group shrank rather than accumulating", NumBoneElements(OriginalSkeleton) < FirstBuild.Num());

	return true;
}

PV_BONE_FACADE_TEST(BonesCanBeReadBackFromACollectionCarryingNoPoints)
{
	using namespace PVBoneFacadeTests;

	FManagedArrayCollection Collection;
	FBoneFacade::DefineSchema(Collection);
	UTEST_FALSE("The collection carries no Points group", Collection.HasGroup(PV::GroupNames::PointGroup));

	TArray<PV::Facades::FBoneNode> Bones = MakeBones(4, /*InPointIndexBase=*/1000);
	FBoneFacade(Collection).SetBoneDataToCollection(Bones);

	const TArray<PV::Facades::FBoneNode> ReadBack = FBoneFacade(Collection).GetBoneDataFromCollection();
	CheckBonesMatch(*this, ReadBack, Bones, TEXT("Read back with no Points group"));

	UTEST_EQUAL("Every bone was read back", ReadBack.Num(), Bones.Num());

	UTEST_EQUAL("The out of range point indices survive the round trip", ReadBack[0].PointIndex, 1000);

	return true;
}

PV_BONE_FACADE_TEST(BoneNodeKeepsTheIncomingBonesWhenOverwriteIsOff)
{
	using namespace PVBoneFacadeTests;

	const UPVMeshData* Source = MakeNodeInput(/*bInCreateBones=*/true);
	UTEST_NOT_NULL("Input chain built", Source);

	const TArray<PV::Facades::FBoneNode> IncomingBones = GetBones(*Source);
	UTEST_TRUE("The input carries bones to keep", IncomingBones.Num() > 0);

	const int32 RebuiltCount = RebuiltBoneCount(Source->GetLOD(0), MakeNodeBoneParams());
	UTEST_TRUE("The node's bone params really do build a different bone set", RebuiltCount > 0 && RebuiltCount != IncomingBones.Num());

	const TUniquePtr<FPCGContext> Context = RunBoneNode(Source, /*bInOverwriteExistingBones=*/false, MakeNodeBoneParams());

	const UPVMeshData* Output = FindNodeOutput(*Context);
	UTEST_NOT_NULL("The node emitted", Output);
	UTEST_EQUAL("The node emitted the whole chain", Output->NumLODs(), Source->NumLODs());

	CheckBonesMatch(*this, GetBones(*Output), IncomingBones, TEXT("With overwrite off"));
	UTEST_TRUE("The emitted skeleton is the one the input arrived with", Output->GetCollection() == Source->GetCollection());

	return true;
}

PV_BONE_FACADE_TEST(BoneNodeOverwritesTheIncomingBonesWhenAskedTo)
{
	using namespace PVBoneFacadeTests;

	const UPVMeshData* Source = MakeNodeInput(/*bInCreateBones=*/true);
	UTEST_NOT_NULL("Input chain built", Source);

	const int32 IncomingCount = NumBoneElements(Source->GetCollection());
	UTEST_TRUE("The input carries bones to overwrite", IncomingCount > 0);

	const FPVBoneBuilderParams BoneParams = MakeNodeBoneParams();
	const int32 RebuiltCount = RebuiltBoneCount(Source->GetLOD(0), BoneParams);
	UTEST_TRUE("The rebuilt bone set is not empty", RebuiltCount > 0);
	UTEST_NOT_EQUAL("The rebuilt bone set differs from the incoming one", RebuiltCount, IncomingCount);

	const TUniquePtr<FPCGContext> Context = RunBoneNode(Source, /*bInOverwriteExistingBones=*/true, BoneParams);

	const UPVMeshData* Output = FindNodeOutput(*Context);
	UTEST_NOT_NULL("The node emitted", Output);

	UTEST_EQUAL("Overwriting builds the set the node's own params describe", NumBoneElements(Output->GetCollection()), RebuiltCount);
	UTEST_NOT_EQUAL("It did not keep the incoming bones", NumBoneElements(Output->GetCollection()), IncomingCount);

	CheckHierarchyIsDenseAndParentFirst(*this, GetBones(*Output), TEXT("With overwrite on"));

	return true;
}

PV_BONE_FACADE_TEST(BoneNodeStillBuildsWhenTheInputCarriesNoBones)
{
	using namespace PVBoneFacadeTests;

	const UPVMeshData* Source = MakeNodeInput(/*bInCreateBones=*/false);
	UTEST_NOT_NULL("Input chain built", Source);
	UTEST_EQUAL("The input carries no bones", NumBoneElements(Source->GetCollection()), 0);

	const FPVBoneBuilderParams BoneParams = MakeNodeBoneParams();
	const int32 BuiltCount = RebuiltBoneCount(Source->GetLOD(0), BoneParams);
	UTEST_TRUE("A bone set can be built from this chain at all", BuiltCount > 0);

	const TUniquePtr<FPCGContext> Context = RunBoneNode(Source, /*bInOverwriteExistingBones=*/false, BoneParams);

	const UPVMeshData* Output = FindNodeOutput(*Context);
	UTEST_NOT_NULL("The node emitted", Output);
	UTEST_EQUAL("The node emitted the whole chain", Output->NumLODs(), Source->NumLODs());

	UTEST_EQUAL("An input with nothing to overwrite is built with Bone Params regardless",
		NumBoneElements(Output->GetCollection()), BuiltCount);
	CheckHierarchyIsDenseAndParentFirst(*this, GetBones(*Output), TEXT("With nothing to overwrite"));

	return true;
}

#undef PV_BONE_FACADE_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
