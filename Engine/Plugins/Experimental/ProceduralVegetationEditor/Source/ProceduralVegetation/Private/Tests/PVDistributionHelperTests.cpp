// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Helpers/PVDistributionHelper.h"

#include "Tests/PVMockTree.h"
#include "Tests/PVTestsCommon.h"

#define PV_DISTRIBUTION_HELPER_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(DistributionHelper, TestName)

namespace PVDistributionHelperTests
{
	using namespace PV::DistributionHelper;

	constexpr float PositionTolerance = 1.0e-3f;

	// Mock tree branches. Branch0 {0,1,2,3,4,5}, Branch1 {2,7,8,9}, Branch2 {8,10,11}, Branch3 {3,6}, with
	// forks at points 2, 3 and 8.
	constexpr int32 TrunkBranch = 0;
	constexpr int32 ForkedBranch = 1;
	constexpr int32 GrandchildBranch = 2;
	constexpr int32 TwoPointBranch = 3;

	struct FInstanceSpec
	{
		int32 BranchIndex = 0;
		float LengthFromRoot = 0.0f;
		FVector3f Pivot = FVector3f::ZeroVector;
		FVector3f UpVector = FVector3f(0.0f, 0.0f, 1.0f);
		FVector3f NormalVector = FVector3f(1.0f, 0.0f, 0.0f);
	};

	static FVector3f GetPosition(const FManagedArrayCollection& InCollection, const int32 InPointIndex)
	{
		return PV::FPointPositionAttribute::GetAttribute(InCollection)[InPointIndex];
	}

	static float GetLengthFromRoot(const FManagedArrayCollection& InCollection, const int32 InPointIndex)
	{
		return PV::FPointLengthFromRootAttribute::GetAttribute(InCollection)[InPointIndex];
	}

	static FVector3f SampleSegment(const FManagedArrayCollection& InCollection, const int32 InPointA, const int32 InPointB,
	                               const float InLengthFromRoot)
	{
		const float LengthA = GetLengthFromRoot(InCollection, InPointA);
		const float Span = GetLengthFromRoot(InCollection, InPointB) - LengthA;
		const float Alpha = FMath::Clamp((InLengthFromRoot - LengthA) / Span, 0.0f, 1.0f);

		return FMath::Lerp(GetPosition(InCollection, InPointA), GetPosition(InCollection, InPointB), Alpha);
	}

	static FQuat MakeFoliageRotation(const FVector3f& InUpVector, const FVector3f& InNormalVector)
	{
		const FVector UpVectorN = FVector(InUpVector).GetSafeNormal();
		if (UpVectorN.IsNearlyZero())
		{
			return FQuat::Identity;
		}

		const FVector NormalVectorN = FVector(InNormalVector).GetSafeNormal();
		FVector OrthogonalizedNormalVectorN = (NormalVectorN - FVector::DotProduct(NormalVectorN, UpVectorN) * UpVectorN).GetSafeNormal();
		if (OrthogonalizedNormalVectorN.IsNearlyZero())
		{
			FVector TempVector;
			UpVectorN.FindBestAxisVectors(TempVector, OrthogonalizedNormalVectorN);
		}

		return FQuat(FRotationMatrix::MakeFromYZ(OrthogonalizedNormalVectorN, UpVectorN));
	}

	static bool ArcEquals(const TConstArrayView<int32> InArc, const TConstArrayView<int32> InExpected)
	{
		if (InArc.Num() != InExpected.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < InArc.Num(); ++Index)
		{
			if (InArc[Index] != InExpected[Index])
			{
				return false;
			}
		}

		return true;
	}

	static TBitArray<> MakeKeepMask(const FManagedArrayCollection& InCollection, const TConstArrayView<int32> InPointsToDrop)
	{
		TBitArray<> KeepMask(true, InCollection.NumElements(PV::GroupNames::PointGroup));
		for (const int32 PointIndex : InPointsToDrop)
		{
			KeepMask[PointIndex] = false;
		}

		return KeepMask;
	}

	static void AddFoliageInstances(FManagedArrayCollection& OutCollection, const TConstArrayView<FInstanceSpec> InSpecs)
	{
		OutCollection.AddGroup(PV::GroupNames::FoliageGroup);
		OutCollection.AddElements(InSpecs.Num(), PV::GroupNames::FoliageGroup);
		PV::FFoliageBranchIDAttribute::AddAttribute(OutCollection, INDEX_NONE);
		PV::FFoliageLengthFromRootAttribute::AddAttribute(OutCollection, 0.0f);
		PV::FFoliagePivotPointAttribute::AddAttribute(OutCollection, FVector3f::ZeroVector);
		PV::FFoliageUpVectorAttribute::AddAttribute(OutCollection, FVector3f::ZeroVector);
		PV::FFoliageNormalVectorAttribute::AddAttribute(OutCollection, FVector3f::ZeroVector);

		const PV::FFoliageBranchIDAttributeView BranchIds = PV::FFoliageBranchIDAttribute::GetAttribute(OutCollection);
		const PV::FFoliageLengthFromRootAttributeView LengthsFromRoot = PV::FFoliageLengthFromRootAttribute::GetAttribute(OutCollection);
		const PV::FFoliagePivotPointAttributeView Pivots = PV::FFoliagePivotPointAttribute::GetAttribute(OutCollection);
		const PV::FFoliageUpVectorAttributeView UpVectors = PV::FFoliageUpVectorAttribute::GetAttribute(OutCollection);
		const PV::FFoliageNormalVectorAttributeView NormalVectors = PV::FFoliageNormalVectorAttribute::GetAttribute(OutCollection);

		for (int32 InstanceIndex = 0; InstanceIndex < InSpecs.Num(); ++InstanceIndex)
		{
			const FInstanceSpec& Spec = InSpecs[InstanceIndex];
			BranchIds[InstanceIndex] = Spec.BranchIndex;
			LengthsFromRoot[InstanceIndex] = Spec.LengthFromRoot;
			Pivots[InstanceIndex] = Spec.Pivot;
			UpVectors[InstanceIndex] = Spec.UpVector;
			NormalVectors[InstanceIndex] = Spec.NormalVector;
		}
	}

	static FVector3f GetPivot(const FManagedArrayCollection& InCollection, const int32 InInstanceIndex)
	{
		return PV::FFoliagePivotPointAttribute::GetAttribute(InCollection)[InInstanceIndex];
	}

	static EReprojectResult ReprojectOne(const FManagedArrayCollection& InCollection, const FBranchArcTable& InSourceArcs,
	                                     const FBranchArcTable& InTargetArcs, const int32 InBranchIndex, const float InLengthFromRoot,
	                                     FVector3f& InOutPivot)
	{
		return ReprojectPivot(
			PV::FPointPositionAttribute::GetAttribute(InCollection),
			PV::FPointLengthFromRootAttribute::GetAttribute(InCollection),
			InSourceArcs.GetArc(InBranchIndex),
			InTargetArcs.GetArc(InBranchIndex),
			InLengthFromRoot,
			InOutPivot);
	}
}

PV_DISTRIBUTION_HELPER_TEST(ArcTableDropsOnlyTheReducedPoints)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {3, 10}), TargetArcs);

	UTEST_EQUAL("Every branch is described", SourceArcs.NumBranches(), PVMockTree::BranchPointIndices.Num());
	UTEST_EQUAL("Reduction never changes the branch count", TargetArcs.NumBranches(), SourceArcs.NumBranches());

	UTEST_TRUE("Trunk keeps every point", ArcEquals(SourceArcs.GetArc(TrunkBranch), PVMockTree::Branch0_PointIndices));
	UTEST_TRUE("Forked branch keeps every point", ArcEquals(SourceArcs.GetArc(ForkedBranch), PVMockTree::Branch1_PointIndices));

	const TArray<int32> ExpectedTrunkArc = {0, 1, 2, 4, 5};
	const TArray<int32> ExpectedGrandchildArc = {8, 11};
	UTEST_TRUE("Trunk drops the reduced point", ArcEquals(TargetArcs.GetArc(TrunkBranch), ExpectedTrunkArc));
	UTEST_TRUE("Grandchild drops the reduced point", ArcEquals(TargetArcs.GetArc(GrandchildBranch), ExpectedGrandchildArc));
	UTEST_TRUE("A branch untouched by the reduction is unchanged",
		ArcEquals(TargetArcs.GetArc(ForkedBranch), PVMockTree::Branch1_PointIndices));

	UTEST_EQUAL("A two point branch can be reduced to one", TargetArcs.GetArc(TwoPointBranch).Num(), 1);

	UTEST_TRUE("The trunk has a positive length", GetLengthFromRoot(*Collection, 5) > GetLengthFromRoot(*Collection, 0));

	for (int32 BranchIndex = 0; BranchIndex < SourceArcs.NumBranches(); ++BranchIndex)
	{
		const TConstArrayView<int32> Arc = SourceArcs.GetArc(BranchIndex);
		for (int32 ArcIndex = 1; ArcIndex < Arc.Num(); ++ArcIndex)
		{
			UTEST_TRUE("Arcs are ordered root to tip",
				GetLengthFromRoot(*Collection, Arc[ArcIndex - 1]) <= GetLengthFromRoot(*Collection, Arc[ArcIndex]));
		}
	}

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(PivotOnASurvivingSegmentDoesNotMove)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {3}), TargetArcs);

	const float LengthFromRoot = 0.5f * (GetLengthFromRoot(*Collection, 0) + GetLengthFromRoot(*Collection, 1));
	const FVector3f AuthoredPivot = SampleSegment(*Collection, 0, 1, LengthFromRoot) + FVector3f(12.0f, -7.0f, 0.0f);

	FVector3f Pivot = AuthoredPivot;
	const EReprojectResult Result = ReprojectOne(*Collection, SourceArcs, TargetArcs, TrunkBranch, LengthFromRoot, Pivot);

	UTEST_EQUAL("The length resolved inside the branch", static_cast<int32>(Result), static_cast<int32>(EReprojectResult::Exact));
	UTEST_TRUE("The pivot is untouched", Pivot.Equals(AuthoredPivot, UE_SMALL_NUMBER));

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(PivotOnARemovedSegmentLandsOnTheSimplifiedChord)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {3}), TargetArcs);

	const float LengthFromRoot = GetLengthFromRoot(*Collection, 3);
	const FVector3f Standoff(0.0f, 9.0f, 0.0f);
	const FVector3f AuthoredPivot = GetPosition(*Collection, 3) + Standoff;

	FVector3f Pivot = AuthoredPivot;
	const EReprojectResult Result = ReprojectOne(*Collection, SourceArcs, TargetArcs, TrunkBranch, LengthFromRoot, Pivot);

	UTEST_EQUAL("The length resolved inside the branch", static_cast<int32>(Result), static_cast<int32>(EReprojectResult::Exact));

	const FVector3f ExpectedBase = SampleSegment(*Collection, 2, 4, LengthFromRoot);
	UTEST_TRUE("The chord really differs from the point it replaced",
		FVector3f::Dist(ExpectedBase, GetPosition(*Collection, 3)) > 10.0f * PositionTolerance);
	UTEST_TRUE("The pivot sits on the chord the coarse mesh is built from", Pivot.Equals(ExpectedBase + Standoff, PositionTolerance));
	UTEST_TRUE("The authored standoff survives exactly", (Pivot - ExpectedBase).Equals(Standoff, PositionTolerance));

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(JunctionInstanceStaysOnItsOwnBranch)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {10}), TargetArcs);

	const float SharedLengthFromRoot = GetLengthFromRoot(*Collection, 10);

	FVector3f ParentPivot = SampleSegment(*Collection, 8, 9, SharedLengthFromRoot) + FVector3f(0.0f, 0.0f, 4.0f);
	const FVector3f AuthoredParentPivot = ParentPivot;
	const EReprojectResult ParentResult = ReprojectOne(*Collection, SourceArcs, TargetArcs, ForkedBranch, SharedLengthFromRoot, ParentPivot);

	UTEST_EQUAL("The parent instance resolved", static_cast<int32>(ParentResult), static_cast<int32>(EReprojectResult::Exact));
	UTEST_TRUE("A point removed from the child branch does not move the parent's foliage",
		ParentPivot.Equals(AuthoredParentPivot, UE_SMALL_NUMBER));

	FVector3f ChildPivot = GetPosition(*Collection, 10) + FVector3f(0.0f, 0.0f, 4.0f);
	const EReprojectResult ChildResult = ReprojectOne(*Collection, SourceArcs, TargetArcs, GrandchildBranch, SharedLengthFromRoot, ChildPivot);

	UTEST_EQUAL("The child instance resolved", static_cast<int32>(ChildResult), static_cast<int32>(EReprojectResult::Exact));
	UTEST_TRUE("The child instance tracks its own branch's chord",
		ChildPivot.Equals(SampleSegment(*Collection, 8, 11, SharedLengthFromRoot) + FVector3f(0.0f, 0.0f, 4.0f), PositionTolerance));
	UTEST_TRUE("The two branches resolve the same length to different places",
		FVector3f::Dist(ChildPivot, ParentPivot) > 10.0f * PositionTolerance);

	FVector3f ForkPivot = GetPosition(*Collection, 8);
	const EReprojectResult ForkResult = ReprojectOne(*Collection, SourceArcs, TargetArcs, GrandchildBranch,
		GetLengthFromRoot(*Collection, 8), ForkPivot);

	UTEST_EQUAL("The fork instance resolved", static_cast<int32>(ForkResult), static_cast<int32>(EReprojectResult::Exact));
	UTEST_TRUE("The fork instance stays on the fork", ForkPivot.Equals(GetPosition(*Collection, 8), PositionTolerance));

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(TipAndRootInstancesStayWelded)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {1, 7}), TargetArcs);

	const FVector3f Standoff(3.0f, 3.0f, 0.0f);

	const FVector3f TipPosition = GetPosition(*Collection, 9);
	FVector3f TipPivot = TipPosition + Standoff;
	const EReprojectResult TipResult = ReprojectOne(*Collection, SourceArcs, TargetArcs, ForkedBranch,
		GetLengthFromRoot(*Collection, 9), TipPivot);

	UTEST_EQUAL("The tip resolved inside the branch", static_cast<int32>(TipResult), static_cast<int32>(EReprojectResult::Exact));
	UTEST_TRUE("The tip leaf stays welded", TipPivot.Equals(TipPosition + Standoff, PositionTolerance));

	FVector3f PastTipPivot = TipPosition + Standoff;
	const EReprojectResult PastTipResult = ReprojectOne(*Collection, SourceArcs, TargetArcs, ForkedBranch,
		GetLengthFromRoot(*Collection, 9) + 100.0f, PastTipPivot);

	UTEST_EQUAL("Past the tip is reported as clamped", static_cast<int32>(PastTipResult), static_cast<int32>(EReprojectResult::ClampedToTip));
	UTEST_TRUE("A length past the tip is not extrapolated", PastTipPivot.Equals(TipPosition + Standoff, PositionTolerance));

	const FVector3f RootPosition = GetPosition(*Collection, 0);
	FVector3f RootPivot = RootPosition + Standoff;
	const EReprojectResult RootResult = ReprojectOne(*Collection, SourceArcs, TargetArcs, TrunkBranch,
		GetLengthFromRoot(*Collection, 0), RootPivot);

	UTEST_EQUAL("The root resolved inside the branch", static_cast<int32>(RootResult), static_cast<int32>(EReprojectResult::Exact));
	UTEST_TRUE("The root leaf stays welded", RootPivot.Equals(RootPosition + Standoff, PositionTolerance));

	FVector3f BeforeRootPivot = RootPosition + Standoff;
	const EReprojectResult BeforeRootResult = ReprojectOne(*Collection, SourceArcs, TargetArcs, TrunkBranch,
		GetLengthFromRoot(*Collection, 0) - 100.0f, BeforeRootPivot);

	UTEST_EQUAL("Before the root is reported as clamped", static_cast<int32>(BeforeRootResult), static_cast<int32>(EReprojectResult::ClampedToRoot));
	UTEST_TRUE("A length before the root is not extrapolated", BeforeRootPivot.Equals(RootPosition + Standoff, PositionTolerance));

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(DegenerateBranchLeavesThePivotAlone)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {3}), TargetArcs);

	const FVector3f AuthoredPivot = GetPosition(*Collection, 6) + FVector3f(0.0f, 0.0f, 5.0f);
	FVector3f Pivot = AuthoredPivot;
	const EReprojectResult Result = ReprojectOne(*Collection, SourceArcs, TargetArcs, TwoPointBranch,
		GetLengthFromRoot(*Collection, 6), Pivot);

	UTEST_EQUAL("A branch with one surviving point is degenerate", static_cast<int32>(Result), static_cast<int32>(EReprojectResult::Degenerate));
	UTEST_TRUE("A degenerate branch leaves its foliage where it was", Pivot.Equals(AuthoredPivot, UE_SMALL_NUMBER));

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(CollectionPassPreservesOrientationAndStandoff)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	const float MovedLengthFromRoot = GetLengthFromRoot(*Collection, 3);
	const float WeldedLengthFromRoot = GetLengthFromRoot(*Collection, 9);
	const FVector3f MovedStandoff(0.0f, 9.0f, 0.0f);

	const TArray<FInstanceSpec> Specs = {
		{TrunkBranch, MovedLengthFromRoot, GetPosition(*Collection, 3) + MovedStandoff, FVector3f(0.0f, 0.0f, 1.0f), FVector3f(1.0f, 0.0f, 0.0f)},
		{ForkedBranch, WeldedLengthFromRoot, GetPosition(*Collection, 9), FVector3f(0.2f, 0.9f, 0.3f), FVector3f(-0.7f, 0.1f, 0.4f)},
		{99, MovedLengthFromRoot, FVector3f::ZeroVector, FVector3f(0.0f, 1.0f, 0.0f), FVector3f(0.0f, 0.0f, 1.0f)}
	};
	AddFoliageInstances(*Collection, Specs);

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {3}), TargetArcs);

	const FReprojectionStats Stats = ReprojectFoliagePivots(*Collection, SourceArcs, TargetArcs);

	UTEST_EQUAL("Both real instances resolved", Stats.NumExact, 2);
	UTEST_EQUAL("Nothing was clamped", Stats.NumClamped, 0);
	UTEST_EQUAL("The unknown branch is reported", Stats.NumMissingBranch, 1);
	UTEST_EQUAL("Nothing was degenerate", Stats.NumDegenerate, 0);

	const FVector3f ExpectedBase = SampleSegment(*Collection, 2, 4, MovedLengthFromRoot);
	UTEST_TRUE("The moved instance keeps its standoff off the coarse chord",
		GetPivot(*Collection, 0).Equals(ExpectedBase + MovedStandoff, PositionTolerance));
	UTEST_TRUE("The welded instance is untouched", GetPivot(*Collection, 1).Equals(GetPosition(*Collection, 9), PositionTolerance));
	UTEST_TRUE("An instance on an unknown branch is left alone", GetPivot(*Collection, 2).Equals(FVector3f::ZeroVector, UE_SMALL_NUMBER));

	const PV::FFoliageUpVectorAttributeConstView UpVectors = PV::FFoliageUpVectorAttribute::GetAttribute(*Collection);
	const PV::FFoliageNormalVectorAttributeConstView NormalVectors = PV::FFoliageNormalVectorAttribute::GetAttribute(*Collection);
	for (int32 InstanceIndex = 0; InstanceIndex < Specs.Num(); ++InstanceIndex)
	{
		UTEST_TRUE("The up vector is bitwise unchanged", UpVectors[InstanceIndex] == Specs[InstanceIndex].UpVector);
		UTEST_TRUE("The normal vector is bitwise unchanged", NormalVectors[InstanceIndex] == Specs[InstanceIndex].NormalVector);
		UTEST_TRUE("The foliage rotation is bitwise unchanged",
			MakeFoliageRotation(UpVectors[InstanceIndex], NormalVectors[InstanceIndex])
				.Equals(MakeFoliageRotation(Specs[InstanceIndex].UpVector, Specs[InstanceIndex].NormalVector), 0.0));
	}

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(CollectionPassIsIdentityWhenNothingWasReduced)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	const TArray<FInstanceSpec> Specs = {
		{TrunkBranch, GetLengthFromRoot(*Collection, 3), GetPosition(*Collection, 3) + FVector3f(0.0f, 9.0f, 0.0f)},
		{GrandchildBranch, GetLengthFromRoot(*Collection, 10), GetPosition(*Collection, 10) + FVector3f(4.0f, 0.0f, 0.0f)}
	};
	AddFoliageInstances(*Collection, Specs);

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	const FReprojectionStats Stats = ReprojectFoliagePivots(*Collection, SourceArcs, SourceArcs);

	UTEST_EQUAL("Every instance resolved", Stats.NumExact, Specs.Num());
	for (int32 InstanceIndex = 0; InstanceIndex < Specs.Num(); ++InstanceIndex)
	{
		UTEST_TRUE("The pivot is untouched", GetPivot(*Collection, InstanceIndex).Equals(Specs[InstanceIndex].Pivot, UE_SMALL_NUMBER));
	}

	return true;
}

PV_DISTRIBUTION_HELPER_TEST(OnlyTheRequestedRunIsReprojected)
{
	using namespace PVDistributionHelperTests;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	const float MovedLengthFromRoot = GetLengthFromRoot(*Collection, 3);
	const FVector3f Standoff(0.0f, 9.0f, 0.0f);
	const FVector3f AuthoredPivot = GetPosition(*Collection, 3) + Standoff;

	const TArray<FInstanceSpec> Specs = {
		{TrunkBranch, MovedLengthFromRoot, AuthoredPivot},
		{TrunkBranch, MovedLengthFromRoot, AuthoredPivot},
		{TrunkBranch, MovedLengthFromRoot, AuthoredPivot}
	};
	AddFoliageInstances(*Collection, Specs);

	FBranchArcTable SourceArcs;
	BuildBranchArcTable(*Collection, SourceArcs);

	FBranchArcTable TargetArcs;
	BuildBranchArcTable(*Collection, MakeKeepMask(*Collection, {3}), TargetArcs);

	const FReprojectionStats Stats = ReprojectFoliagePivots(*Collection, SourceArcs, TargetArcs, 1, 2);

	UTEST_EQUAL("Only the run's instances were resolved", Stats.NumExact, 2);

	const FVector3f ExpectedBase = SampleSegment(*Collection, 2, 4, MovedLengthFromRoot);
	UTEST_TRUE("An instance before the run is untouched", GetPivot(*Collection, 0).Equals(AuthoredPivot, UE_SMALL_NUMBER));
	UTEST_TRUE("The run's first instance moved onto the coarse chord",
		GetPivot(*Collection, 1).Equals(ExpectedBase + Standoff, PositionTolerance));
	UTEST_TRUE("The run's last instance moved onto the coarse chord",
		GetPivot(*Collection, 2).Equals(ExpectedBase + Standoff, PositionTolerance));

	const FReprojectionStats OverrunStats = ReprojectFoliagePivots(*Collection, SourceArcs, TargetArcs, 2, 100);
	UTEST_EQUAL("A run past the last instance stops there", OverrunStats.NumExact, 1);

	return true;
}

#undef PV_DISTRIBUTION_HELPER_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
