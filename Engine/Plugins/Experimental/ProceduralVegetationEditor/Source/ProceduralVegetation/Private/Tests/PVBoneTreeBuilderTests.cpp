// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBoneFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVAttributesHelper.h"
#include "Helpers/PVImportHelpers.h"
#include "Helpers/PVPlantTraversalHelper.h"

#include "Implementations/PVBoneBuilder.h"

#include "Tests/PVMockTree.h"
#include "Tests/PVTestsCommon.h"

#include "Utils/PVAttributes.h"

#define PV_BONE_TREE_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(BoneTree, TestName)

namespace PVBoneTreeBuilderTests
{
	using namespace PVTestsCommon;
	using PV::Facades::FBoneFacade;

	// FBoneNode is also an engine animation type, so the PV one is always spelled out here.
	using FPVBoneNode = PV::Facades::FBoneNode;

	constexpr float UncappedArcLength = 0.0f;

	static FManagedArrayCollection MakeStraightSkeleton(const int32 InNumPoints, const float InSpacing)
	{
		TArray<FVector3f> Points;
		Points.Reserve(InNumPoints);

		TArray<int32> BranchPointIndices;
		BranchPointIndices.Reserve(InNumPoints);

		for (int32 PointIndex = 0; PointIndex < InNumPoints; ++PointIndex)
		{
			Points.Emplace(0.0f, 0.0f, PointIndex * InSpacing);
			BranchPointIndices.Add(PointIndex);
		}

		return PVMockTreeCollection::MakeSkeleton(Points, {BranchPointIndices});
	}

	static FManagedArrayCollection MakeTwoPlantSkeleton(const FVector3f& InFirstOffset, const FVector3f& InSecondOffset)
	{
		TArray<float> PointRadii;
		PointRadii.Init(1.0f, PVMockTree::Points.Num());

		TArray<FVector3f> FirstPoints;
		TArray<FVector3f> SecondPoints;
		FirstPoints.Reserve(PVMockTree::Points.Num());
		SecondPoints.Reserve(PVMockTree::Points.Num());
		for (const FVector3f& Point : PVMockTree::Points)
		{
			FirstPoints.Add(Point + InFirstOffset);
			SecondPoints.Add(Point + InSecondOffset);
		}

		const FPVBranchHierarchyDescription Hierarchies[] = {
			PV::ImportHelper::CreateBranchHierarchyFromPoints(FirstPoints, PointRadii, PVMockTree::BranchPointIndices),
			PV::ImportHelper::CreateBranchHierarchyFromPoints(SecondPoints, PointRadii, PVMockTree::BranchPointIndices)
		};

		FManagedArrayCollection Skeleton;
		PV::ImportHelper::GenerateGrowthDataFromBranchHierarchies(Skeleton, Hierarchies);

		PVMockTreeCollection::AddNjordPixelIndex(Skeleton);

		return Skeleton;
	}

	static FManagedArrayCollection MakeRefinedMockTreeSkeleton()
	{
		TArray<FVector3f> Points = PVMockTree::Points;

		TArray<float> NjordPixelIndices;
		NjordPixelIndices.Reserve(2 * Points.Num());
		for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
		{
			NjordPixelIndices.Add(static_cast<float>(PointIndex));
		}

		TArray<TArray<int32>> BranchPointIndices;
		BranchPointIndices.Reserve(PVMockTree::BranchPointIndices.Num());

		for (const TArray<int32>& SourcePoints : PVMockTree::BranchPointIndices)
		{
			TArray<int32>& RefinedPoints = BranchPointIndices.AddDefaulted_GetRef();
			RefinedPoints.Reserve(2 * SourcePoints.Num());
			RefinedPoints.Add(SourcePoints[0]);

			for (int32 SourceIndex = 1; SourceIndex < SourcePoints.Num(); ++SourceIndex)
			{
				const int32 PreviousPointIndex = SourcePoints[SourceIndex - 1];

				RefinedPoints.Add(Points.Num());
				Points.Add(0.5f * (PVMockTree::Points[PreviousPointIndex] + PVMockTree::Points[SourcePoints[SourceIndex]]));
				NjordPixelIndices.Add(static_cast<float>(PreviousPointIndex) + 0.5f);

				RefinedPoints.Add(SourcePoints[SourceIndex]);
			}
		}

		FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeSkeleton(Points, BranchPointIndices);

		PV::FPointNjordPixelIndexAttributeView NjordPixelIndex = PV::FPointNjordPixelIndexAttribute::GetAttribute(Skeleton);
		for (int32 PointIndex = 0; PointIndex < NjordPixelIndices.Num(); ++PointIndex)
		{
			NjordPixelIndex[PointIndex] = NjordPixelIndices[PointIndex];
		}

		return Skeleton;
	}

	struct FPointTree
	{
		TArray<int32> ParentPointIndex;
		TArray<int32> ChildCount;
		TArray<bool> bHasChildBranch;

		bool IsRoot(const int32 InPointIndex) const
		{
			return ParentPointIndex[InPointIndex] == INDEX_NONE;
		}

		bool IsPinned(const int32 InPointIndex) const
		{
			return IsRoot(InPointIndex) || ChildCount[InPointIndex] != 1 || bHasChildBranch[InPointIndex];
		}

		int32 NumPinned() const
		{
			int32 Count = 0;
			for (int32 PointIndex = 0; PointIndex < ParentPointIndex.Num(); ++PointIndex)
			{
				Count += IsPinned(PointIndex) ? 1 : 0;
			}
			return Count;
		}
	};

	static FPointTree MakePointTree(const FManagedArrayCollection& InSkeleton)
	{
		const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::GetAttribute(InSkeleton);
		const PV::FBranchParentNumberAttributeConstView BranchParentNumber = PV::FBranchParentNumberAttribute::GetAttribute(InSkeleton);

		const int32 NumPoints = InSkeleton.NumElements(PV::GroupNames::PointGroup);

		FPointTree Tree;
		Tree.ParentPointIndex.Init(INDEX_NONE, NumPoints);
		Tree.ChildCount.Init(0, NumPoints);
		Tree.bHasChildBranch.Init(false, NumPoints);

		for (int32 BranchIndex = 0; BranchIndex < BranchPoints.Num(); ++BranchIndex)
		{
			const TArray<int32>& Points = BranchPoints[BranchIndex];
			for (int32 BranchPointIndex = 1; BranchPointIndex < Points.Num(); ++BranchPointIndex)
			{
				Tree.ParentPointIndex[Points[BranchPointIndex]] = Points[BranchPointIndex - 1];
				++Tree.ChildCount[Points[BranchPointIndex - 1]];
			}

			if (Points.IsEmpty() || PV::PlantTraversalHelper::IsTrunk(BranchParentNumber, BranchIndex))
			{
				continue;
			}

			Tree.bHasChildBranch[Points[0]] = true;
		}

		return Tree;
	}

	static TArray<int32> MakeBoneByPoint(const FManagedArrayCollection& InSkeleton, const TConstArrayView<FPVBoneNode> InBones)
	{
		TArray<int32> BoneByPoint;
		BoneByPoint.Init(INDEX_NONE, InSkeleton.NumElements(PV::GroupNames::PointGroup));

		for (const FPVBoneNode& Bone : InBones)
		{
			if (BoneByPoint.IsValidIndex(Bone.PointIndex))
			{
				BoneByPoint[Bone.PointIndex] = Bone.BoneIndex;
			}
		}

		return BoneByPoint;
	}

	static int32 GetHierarchyDepth(const TConstArrayView<FPVBoneNode> InBones)
	{
		TArray<int32> DepthPerBone;
		DepthPerBone.Init(1, InBones.Num());

		int32 MaxDepth = InBones.IsEmpty() ? 0 : 1;
		for (int32 BoneIndex = 0; BoneIndex < InBones.Num(); ++BoneIndex)
		{
			const int32 ParentBoneIndex = InBones[BoneIndex].ParentBoneIndex;
			if (DepthPerBone.IsValidIndex(ParentBoneIndex) && ParentBoneIndex < BoneIndex)
			{
				DepthPerBone[BoneIndex] = DepthPerBone[ParentBoneIndex] + 1;
			}

			MaxDepth = FMath::Max(MaxDepth, DepthPerBone[BoneIndex]);
		}

		return MaxDepth;
	}

	static bool BuildBones(FManagedArrayCollection& InOutSkeleton, const float InReductionStrength, const float InMaxBoneArcLength,
	                       TArray<FPVBoneNode>& OutBones)
	{
		FPVBoneBuilderParams Params;
		Params.ReductionStrength = InReductionStrength;
		Params.MaxBoneArcLength = InMaxBoneArcLength;

		if (!FPVBoneBuilder::CreateBones(InOutSkeleton, Params))
		{
			return false;
		}

		OutBones = FBoneFacade(InOutSkeleton).GetBoneDataFromCollection();

		return !OutBones.IsEmpty();
	}
}

PV_BONE_TREE_TEST(AJunctionOrTipIsNeverCollapsedAtAnyStrength)
{
	using namespace PVBoneTreeBuilderTests;

	FManagedArrayCollection Reference = PVMockTreeCollection::MakeMockTreeSkeleton();
	const FPointTree Tree = MakePointTree(Reference);
	UTEST_TRUE("The mock tree carries pinned points", Tree.NumPinned() > 0);

	for (const float ReductionStrength : ReductionStrengths)
	{
		const FString What = FString::Printf(TEXT("Reduction %.2f"), ReductionStrength);

		FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
		TArray<FPVBoneNode> Bones;
		UTEST_TRUE(What + TEXT(" built bones"), BuildBones(Skeleton, ReductionStrength, UncappedArcLength, Bones));

		const TArray<int32> BoneByPoint = MakeBoneByPoint(Skeleton, Bones);
		for (int32 PointIndex = 0; PointIndex < BoneByPoint.Num(); ++PointIndex)
		{
			if (!Tree.IsPinned(PointIndex))
			{
				continue;
			}

			UTEST_TRUE(FString::Printf(TEXT("%s keeps a bone on pinned point %d"), *What, PointIndex),
				BoneByPoint[PointIndex] != INDEX_NONE);
		}
	}

	return true;
}

PV_BONE_TREE_TEST(TheHierarchyIsDenseParentFirstAndSingleRooted)
{
	using namespace PVBoneTreeBuilderTests;

	TArray<int32> DepthPerStrength;
	DepthPerStrength.Reserve(ReductionStrengths.Num());

	for (const float ReductionStrength : ReductionStrengths)
	{
		const FString What = FString::Printf(TEXT("Reduction %.2f"), ReductionStrength);

		FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
		TArray<FPVBoneNode> Bones;
		UTEST_TRUE(What + TEXT(" built bones"), BuildBones(Skeleton, ReductionStrength, UncappedArcLength, Bones));

		CheckHierarchyIsDenseAndParentFirst(*this, Bones, What);

		int32 NumBonesParentedBelowTheRoot = 0;
		int32 NumBonesParentedToTheRoot = 0;
		for (const FPVBoneNode& Bone : Bones)
		{
			NumBonesParentedBelowTheRoot += Bone.ParentBoneIndex > 0 ? 1 : 0;
			NumBonesParentedToTheRoot += Bone.ParentBoneIndex == 0 ? 1 : 0;
		}

		UTEST_TRUE(What + TEXT(" keeps bones parented below the root rather than flattening onto it"),
			NumBonesParentedBelowTheRoot > 0);

		UTEST_EQUAL(What + TEXT(" hangs only the trunk off the root, so no chain was orphaned by reduction"),
			NumBonesParentedToTheRoot, 1);

		DepthPerStrength.Add(GetHierarchyDepth(Bones));
	}

	UTEST_TRUE("The unreduced hierarchy is a chain rather than a fan", DepthPerStrength[0] >= 4);

	return true;
}

PV_BONE_TREE_TEST(EveryBoneParentsToItsNearestBonedAncestor)
{
	using namespace PVBoneTreeBuilderTests;

	for (const float ReductionStrength : ReductionStrengths)
	{
		const FString What = FString::Printf(TEXT("Reduction %.2f"), ReductionStrength);

		FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
		TArray<FPVBoneNode> Bones;
		UTEST_TRUE(What + TEXT(" built bones"), BuildBones(Skeleton, ReductionStrength, UncappedArcLength, Bones));

		const FPointTree Tree = MakePointTree(Skeleton);
		const TArray<int32> BoneByPoint = MakeBoneByPoint(Skeleton, Bones);

		for (const FPVBoneNode& Bone : Bones)
		{
			int32 ExpectedParentBoneIndex = INDEX_NONE;
			for (int32 AncestorPointIndex = Tree.ParentPointIndex[Bone.PointIndex];
				AncestorPointIndex != INDEX_NONE;
				AncestorPointIndex = Tree.ParentPointIndex[AncestorPointIndex])
			{
				if (BoneByPoint[AncestorPointIndex] != INDEX_NONE)
				{
					ExpectedParentBoneIndex = BoneByPoint[AncestorPointIndex];
					break;
				}
			}

			UTEST_EQUAL(FString::Printf(TEXT("%s bone %d on point %d parents topologically"), *What, Bone.BoneIndex, Bone.PointIndex),
				Bone.ParentBoneIndex, ExpectedParentBoneIndex);

			const FVector ParentPosition = Bones.IsValidIndex(Bone.ParentBoneIndex)
				? Bones[Bone.ParentBoneIndex].AbsolutePosition
				: FVector::ZeroVector;
			UTEST_TRUE(FString::Printf(TEXT("%s bone %d spans the gap to its parent"), *What, Bone.BoneIndex),
				Bone.BoneTransform.GetLocation().Equals(Bone.AbsolutePosition - ParentPosition, 0.01));
		}
	}

	return true;
}

PV_BONE_TREE_TEST(AFusedChildBranchParentsToTheSharedJunction)
{
	using namespace PVBoneTreeBuilderTests;

	FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
	TArray<FPVBoneNode> Bones;
	UTEST_TRUE("Built bones", BuildBones(Skeleton, 0.0f, UncappedArcLength, Bones));

	const TArray<int32> BoneByPoint = MakeBoneByPoint(Skeleton, Bones);

	const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::GetAttribute(Skeleton);
	const PV::FBranchParentNumberAttributeConstView BranchParentNumber = PV::FBranchParentNumberAttribute::GetAttribute(Skeleton);

	int32 NumFusedBranches = 0;
	for (int32 BranchIndex = 0; BranchIndex < BranchPoints.Num(); ++BranchIndex)
	{
		if (PV::PlantTraversalHelper::IsTrunk(BranchParentNumber, BranchIndex) || BranchPoints[BranchIndex].Num() < 2)
		{
			continue;
		}
		++NumFusedBranches;

		const int32 JunctionPointIndex = BranchPoints[BranchIndex][0];
		const int32 FirstOwnedPointIndex = BranchPoints[BranchIndex][1];

		const FString What = FString::Printf(TEXT("Branch %d"), BranchIndex);
		UTEST_TRUE(What + TEXT(" has a bone on its shared junction"), BoneByPoint[JunctionPointIndex] != INDEX_NONE);
		UTEST_TRUE(What + TEXT(" has a bone on its first owned point"), BoneByPoint[FirstOwnedPointIndex] != INDEX_NONE);

		const FPVBoneNode& FirstOwnedBone = Bones[BoneByPoint[FirstOwnedPointIndex]];
		UTEST_EQUAL(What + TEXT(" parents its first owned bone to the shared junction"),
			FirstOwnedBone.ParentBoneIndex, BoneByPoint[JunctionPointIndex]);

		UTEST_TRUE(What + TEXT(" leaves the junction bone on the parent branch"),
			Bones[BoneByPoint[JunctionPointIndex]].BranchIndex != BranchIndex);
	}

	UTEST_TRUE("The mock tree carries fused branches to check", NumFusedBranches > 0);

	return true;
}

PV_BONE_TREE_TEST(StrengthZeroKeepsOneBonePerCandidatePoint)
{
	using namespace PVBoneTreeBuilderTests;

	FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
	TArray<FPVBoneNode> Bones;
	UTEST_TRUE("Built bones", BuildBones(Skeleton, 0.0f, UncappedArcLength, Bones));

	const int32 NumPoints = Skeleton.NumElements(PV::GroupNames::PointGroup);
	UTEST_EQUAL("One bone per candidate point", Bones.Num(), NumPoints);

	const TArray<int32> BoneByPoint = MakeBoneByPoint(Skeleton, Bones);
	for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Point %d carries a bone"), PointIndex), BoneByPoint[PointIndex] != INDEX_NONE);
	}

	return true;
}

PV_BONE_TREE_TEST(StrengthOneKeepsExactlyThePinnedSet)
{
	using namespace PVBoneTreeBuilderTests;

	FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
	TArray<FPVBoneNode> Bones;
	UTEST_TRUE("Built bones", BuildBones(Skeleton, 1.0f, UncappedArcLength, Bones));

	const FPointTree Tree = MakePointTree(Skeleton);
	UTEST_EQUAL("Full reduction keeps the pinned set and nothing else", Bones.Num(), Tree.NumPinned());

	const TArray<int32> BoneByPoint = MakeBoneByPoint(Skeleton, Bones);
	for (int32 PointIndex = 0; PointIndex < BoneByPoint.Num(); ++PointIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Point %d is boned only if it is pinned"), PointIndex),
			(BoneByPoint[PointIndex] != INDEX_NONE) == Tree.IsPinned(PointIndex));
	}

	UTEST_TRUE("The mock tree has collapsible chain nodes to lose", Bones.Num() < BoneByPoint.Num());

	return true;
}

PV_BONE_TREE_TEST(ReductionStrengthSpansARangeOfBoneCounts)
{
	using namespace PVBoneTreeBuilderTests;

	TArray<int32> BoneCounts;
	BoneCounts.Reserve(ReductionStrengths.Num());

	for (const float ReductionStrength : ReductionStrengths)
	{
		FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
		TArray<FPVBoneNode> Bones;
		UTEST_TRUE(FString::Printf(TEXT("Reduction %.2f built bones"), ReductionStrength),
			BuildBones(Skeleton, ReductionStrength, UncappedArcLength, Bones));

		BoneCounts.Add(Bones.Num());
	}

	for (int32 StrengthIndex = 1; StrengthIndex < BoneCounts.Num(); ++StrengthIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Reduction %.2f is no denser than %.2f"),
				ReductionStrengths[StrengthIndex], ReductionStrengths[StrengthIndex - 1]),
			BoneCounts[StrengthIndex] <= BoneCounts[StrengthIndex - 1]);
	}

	UTEST_TRUE("A mid strength sits strictly between the extremes",
		BoneCounts[2] < BoneCounts[0] && BoneCounts[2] > BoneCounts.Last());

	return true;
}

PV_BONE_TREE_TEST(AStraightRunLongerThanTheArcCapStillReceivesIntermediateBones)
{
	using namespace PVBoneTreeBuilderTests;

	constexpr int32 NumPoints = 12;
	constexpr float PointSpacing = 100.0f;
	constexpr float MaxBoneArcLength = 2.0f;

	FManagedArrayCollection UncappedSkeleton = MakeStraightSkeleton(NumPoints, PointSpacing);
	TArray<FPVBoneNode> UncappedBones;
	UTEST_TRUE("Built uncapped bones", BuildBones(UncappedSkeleton, 1.0f, UncappedArcLength, UncappedBones));
	UTEST_EQUAL("Uncapped, a straight run collapses onto its endpoints", UncappedBones.Num(), 2);

	FManagedArrayCollection CappedSkeleton = MakeStraightSkeleton(NumPoints, PointSpacing);
	TArray<FPVBoneNode> CappedBones;
	UTEST_TRUE("Built capped bones", BuildBones(CappedSkeleton, 1.0f, MaxBoneArcLength, CappedBones));
	UTEST_TRUE("The cap re-inserts intermediate bones", CappedBones.Num() > UncappedBones.Num());

	const PV::FPointLengthFromRootAttributeConstView LengthFromRoot = PV::FPointLengthFromRootAttribute::GetAttribute(CappedSkeleton);
	for (const FPVBoneNode& Bone : CappedBones)
	{
		if (!CappedBones.IsValidIndex(Bone.ParentBoneIndex))
		{
			continue;
		}

		const float SpanLength = LengthFromRoot[Bone.PointIndex] - LengthFromRoot[CappedBones[Bone.ParentBoneIndex].PointIndex];
		UTEST_TRUE(FString::Printf(TEXT("Bone %d spans %.3f m, within the cap"), Bone.BoneIndex, SpanLength),
			SpanLength <= MaxBoneArcLength + UE_KINDA_SMALL_NUMBER);
	}

	UTEST_TRUE("The cap never invents candidates", CappedBones.Num() <= NumPoints);

	return true;
}

PV_BONE_TREE_TEST(TheDefaultArcCapBoundsEveryBoneSpanWithoutDisturbingATypicalPlant)
{
	using namespace PVBoneTreeBuilderTests;

	constexpr float DefaultCap = PV::Facades::DefaultMaxBoneArcLength;

	FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
	TArray<FPVBoneNode> DefaultCapBones;
	UTEST_TRUE("Built bones under the default cap", BuildBones(Skeleton, 1.0f, DefaultCap, DefaultCapBones));

	FManagedArrayCollection UncappedSkeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
	TArray<FPVBoneNode> UncappedBones;
	UTEST_TRUE("Built bones with no cap", BuildBones(UncappedSkeleton, 1.0f, UncappedArcLength, UncappedBones));

	UTEST_EQUAL("The default cap leaves a typical plant alone", DefaultCapBones.Num(), UncappedBones.Num());

	constexpr int32 NumPoints = 20;
	constexpr float PointSpacing = 200.0f;

	FManagedArrayCollection LongSkeleton = MakeStraightSkeleton(NumPoints, PointSpacing);
	TArray<FPVBoneNode> LongBones;
	UTEST_TRUE("Built bones on a branch longer than the default cap", BuildBones(LongSkeleton, 1.0f, DefaultCap, LongBones));
	UTEST_TRUE("The default cap re-inserts intermediate bones on a long branch", LongBones.Num() > 2);

	const PV::FPointLengthFromRootAttributeConstView LengthFromRoot = PV::FPointLengthFromRootAttribute::GetAttribute(LongSkeleton);
	for (const FPVBoneNode& Bone : LongBones)
	{
		if (!LongBones.IsValidIndex(Bone.ParentBoneIndex))
		{
			continue;
		}

		const float SpanLength = LengthFromRoot[Bone.PointIndex] - LengthFromRoot[LongBones[Bone.ParentBoneIndex].PointIndex];
		UTEST_TRUE(FString::Printf(TEXT("Bone %d spans %.3f m, within the default cap"), Bone.BoneIndex, SpanLength),
			SpanLength <= DefaultCap + UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

PV_BONE_TREE_TEST(ARefinedSkeletonIsBonedOnlyOnItsCanonicalPoints)
{
	using namespace PVBoneTreeBuilderTests;

	const int32 NumCanonicalPoints = PVMockTree::Points.Num();

	for (const float ReductionStrength : ReductionStrengths)
	{
		const FString What = FString::Printf(TEXT("Reduction %.2f"), ReductionStrength);

		FManagedArrayCollection RefinedSkeleton = MakeRefinedMockTreeSkeleton();
		UTEST_TRUE(What + TEXT(" refined skeleton carries subdivided points"),
			RefinedSkeleton.NumElements(PV::GroupNames::PointGroup) > NumCanonicalPoints);

		TArray<FPVBoneNode> RefinedBones;
		UTEST_TRUE(What + TEXT(" built bones on the refined skeleton"),
			BuildBones(RefinedSkeleton, ReductionStrength, UncappedArcLength, RefinedBones));

		FManagedArrayCollection CanonicalSkeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
		TArray<FPVBoneNode> CanonicalBones;
		UTEST_TRUE(What + TEXT(" built bones on the canonical skeleton"),
			BuildBones(CanonicalSkeleton, ReductionStrength, UncappedArcLength, CanonicalBones));

		UTEST_EQUAL(What + TEXT(" bones a refined skeleton exactly as densely as its canonical one"),
			RefinedBones.Num(), CanonicalBones.Num());

		CheckHierarchyIsDenseAndParentFirst(*this, RefinedBones, What);

		const PV::FPointNjordPixelIndexAttributeConstView NjordPixelIndex =
			PV::FPointNjordPixelIndexAttribute::GetAttribute(RefinedSkeleton);

		for (const FPVBoneNode& Bone : RefinedBones)
		{
			UTEST_TRUE(FString::Printf(TEXT("%s bone %d sits on a canonical point"), *What, Bone.BoneIndex),
				PV::AttributesHelper::IsOriginalSkeletonPoint(NjordPixelIndex[Bone.PointIndex]));
			UTEST_TRUE(FString::Printf(TEXT("%s bone %d sits on a point of the canonical set"), *What, Bone.BoneIndex),
				Bone.PointIndex < NumCanonicalPoints);
		}
	}

	return true;
}

PV_BONE_TREE_TEST(ASkeletonMissingTheBuildAttributesProducesNoBones)
{
	using namespace PVBoneTreeBuilderTests;

	AddExpectedError(TEXT("Cannot create bones"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/0);

	TArray<float> PointRadii;
	PointRadii.Init(1.0f, PVMockTree::Points.Num());

	FManagedArrayCollection Skeleton;
	UTEST_TRUE("Growth data generated", PV::ImportHelper::GenerateGrowthDataFromBranchHierarchy(
		Skeleton,
		PV::ImportHelper::CreateBranchHierarchyFromPoints(PVMockTree::Points, PointRadii, PVMockTree::BranchPointIndices)));
	UTEST_FALSE("The skeleton carries no njord pixel index",
		PV::FPointNjordPixelIndexAttribute::FindAttribute(Skeleton).IsValid());

	FBoneFacade::DefineSchema(Skeleton);

	TArray<FPVBoneNode> Bones;
	UTEST_FALSE("A skeleton missing a build attribute builds no bones",
		FBoneFacade(Skeleton).CreateBoneData(Bones, 0.0f, UncappedArcLength));
	UTEST_EQUAL("And hands back no bones", Bones.Num(), 0);

	FManagedArrayCollection Empty;
	FBoneFacade::DefineSchema(Empty);
	UTEST_FALSE("A collection with no growth data builds no bones",
		FBoneFacade(Empty).CreateBoneData(Bones, 0.0f, UncappedArcLength));

	return true;
}

PV_BONE_TREE_TEST(SeveralPlantsHangOffOneSyntheticRootAtTheOrigin)
{
	using namespace PVBoneTreeBuilderTests;

	const FVector3f FirstOffset(150.0f, -75.0f, 25.0f);
	const FVector3f SecondOffset(-200.0f, 300.0f, 40.0f);

	FManagedArrayCollection Skeleton = MakeTwoPlantSkeleton(FirstOffset, SecondOffset);

	const PV::FBranchParentNumberAttributeConstView BranchParentNumber = PV::FBranchParentNumberAttribute::GetAttribute(Skeleton);
	UTEST_EQUAL("The fixture carries two trunks", PV::PlantTraversalHelper::GetTrunkIndices(BranchParentNumber).Num(), 2);

	TArray<FPVBoneNode> Bones;
	UTEST_TRUE("Built bones", BuildBones(Skeleton, 0.0f, UncappedArcLength, Bones));

	UTEST_EQUAL("The synthetic root is bone 0", Bones[0].BoneIndex, 0);
	UTEST_TRUE("The synthetic root is parentless", Bones[0].ParentBoneIndex == INDEX_NONE);
	UTEST_TRUE("The synthetic root sits on no point", Bones[0].PointIndex == INDEX_NONE);
	UTEST_TRUE("The synthetic root sits at the origin", Bones[0].AbsolutePosition.IsNearlyZero());

	int32 NumTrunkRootBones = 0;
	for (const FPVBoneNode& Bone : Bones)
	{
		if (Bone.ParentBoneIndex != 0)
		{
			continue;
		}
		++NumTrunkRootBones;

		UTEST_FALSE("A trunk root bone sits away from the origin", Bone.AbsolutePosition.IsNearlyZero());

		UTEST_TRUE("A trunk root bone's pose reaches its own position",
			Bone.BoneTransform.GetLocation().Equals(Bone.AbsolutePosition, 0.01));
	}

	UTEST_EQUAL("Both trunks hang off the synthetic root", NumTrunkRootBones, 2);

	return true;
}

PV_BONE_TREE_TEST(ChainingTwoReductionsMatchesABuildThatNeverSawTheFirst)
{
	using namespace PVBoneTreeBuilderTests;

	FManagedArrayCollection Skeleton = PVMockTreeCollection::MakeMockTreeSkeleton();

	TArray<FPVBoneNode> FirstBones;
	UTEST_TRUE("First reduction built bones", BuildBones(Skeleton, 0.0f, UncappedArcLength, FirstBones));

	TArray<FPVBoneNode> SecondBones;
	UTEST_TRUE("Second reduction built bones", BuildBones(Skeleton, 1.0f, UncappedArcLength, SecondBones));
	UTEST_TRUE("The second reduction is stronger than the first", SecondBones.Num() < FirstBones.Num());

	FManagedArrayCollection FreshSkeleton = PVMockTreeCollection::MakeMockTreeSkeleton();
	TArray<FPVBoneNode> FreshBones;
	UTEST_TRUE("Fresh build produced bones", BuildBones(FreshSkeleton, 1.0f, UncappedArcLength, FreshBones));
	UTEST_EQUAL("Chaining yields the same bone count as building once", SecondBones.Num(), FreshBones.Num());

	for (int32 BoneIndex = 0; BoneIndex < FreshBones.Num(); ++BoneIndex)
	{
		const FString What = FString::Printf(TEXT("Chained bone %d"), BoneIndex);
		UTEST_EQUAL(What + TEXT(" sits on the same point"), SecondBones[BoneIndex].PointIndex, FreshBones[BoneIndex].PointIndex);
		UTEST_EQUAL(What + TEXT(" carries the same parent"), SecondBones[BoneIndex].ParentBoneIndex, FreshBones[BoneIndex].ParentBoneIndex);
	}

	return true;
}

#undef PV_BONE_TREE_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
