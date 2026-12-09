// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "PVCommon.h"

#include "Containers/ArrayView.h"
#include "Containers/Set.h"

#include "DataTypes/PVLODTier.h"

#include "Tests/PVTestsCommon.h"

#define PV_LOD_TIER_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(LODTier, TestName)

namespace PVLODTierTests
{
	using namespace PV::LOD;

	// The chain the four example tiers are written against.
	constexpr int32 SpecLODCount = 5;

	static FPVLODTier MakeRangeTier(const int32 InFirstLOD, const int32 InLastLOD, const bool bInIncludeAllRemainingLODs = false)
	{
		FPVLODTier Tier;
		Tier.TierName = "Range Tier";
		Tier.SelectionMode = EPVLODTierSelectionMode::Range;
		Tier.FirstLOD = InFirstLOD;
		Tier.LastLOD = InLastLOD;
		Tier.bIncludeAllRemainingLODs = bInIncludeAllRemainingLODs;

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

	static int32 AsInt(const EPVLODTierIssue InIssues)
	{
		return static_cast<int32>(InIssues);
	}

	static bool IsWellFormed(const FPVResolvedLODTier& InResolved, const int32 InSourceLODCount)
	{
		for (int32 EmittedIndex = 0; EmittedIndex < InResolved.SourceLODIndices.Num(); ++EmittedIndex)
		{
			const int32 SourceIndex = InResolved.SourceLODIndices[EmittedIndex];
			if (SourceIndex < 0 || SourceIndex >= InSourceLODCount)
			{
				return false;
			}

			if (EmittedIndex > 0 && SourceIndex <= InResolved.SourceLODIndices[EmittedIndex - 1])
			{
				return false;
			}
		}

		return true;
	}

	static bool IndicesEqual(const TConstArrayView<int32> InIndices, const TConstArrayView<int32> InExpected)
	{
		if (InIndices.Num() != InExpected.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < InIndices.Num(); ++Index)
		{
			if (InIndices[Index] != InExpected[Index])
			{
				return false;
			}
		}

		return true;
	}
}

PV_LOD_TIER_TEST(EmptyTierSelectsNothingAndReportsNothing)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Resolved;
	ResolveTier(MakeExplicitTier({}), SpecLODCount, Resolved);

	UTEST_TRUE("An empty tier is well formed", IsWellFormed(Resolved, SpecLODCount));
	UTEST_EQUAL("An empty explicit list selects nothing", Resolved.SourceLODIndices.Num(), 0);
	UTEST_FALSE("A tier that selects nothing must not emit", Resolved.ShouldEmit());

	UTEST_EQUAL("An empty tier raises no issue", AsInt(Resolved.IssueMask()), AsInt(EPVLODTierIssue::None));
	UTEST_EQUAL("An empty tier produces no diagnostics", Resolved.IssueReports.Num(), 0);

	return true;
}

PV_LOD_TIER_TEST(SingleLODTierTakesOnlyThatLOD)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Nanite;
	ResolveTier(MakeRangeTier(0, 0), SpecLODCount, Nanite);

	UTEST_TRUE("A one long range is well formed", IsWellFormed(Nanite, SpecLODCount));
	UTEST_TRUE("Nanite takes LOD 0 alone", IndicesEqual(Nanite.SourceLODIndices, {0}));
	UTEST_TRUE("Nanite emits", Nanite.ShouldEmit());
	UTEST_EQUAL("Nanite raises no issue", AsInt(Nanite.IssueMask()), AsInt(EPVLODTierIssue::None));

	FPVResolvedLODTier Single;
	ResolveTier(MakeExplicitTier({3}), SpecLODCount, Single);

	UTEST_TRUE("A one entry explicit tier is well formed", IsWellFormed(Single, SpecLODCount));
	UTEST_EQUAL("It selects one LOD", Single.SourceLODIndices.Num(), 1);
	UTEST_EQUAL("Source LOD 3 becomes the tier's LOD 0", Single.SourceLODIndices[0], 3);
	UTEST_EQUAL("It raises no issue", AsInt(Single.IssueMask()), AsInt(EPVLODTierIssue::None));

	return true;
}

PV_LOD_TIER_TEST(ContiguousRangeIsReindexedFromZero)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Desktop;
	ResolveTier(MakeRangeTier(0, 3), SpecLODCount, Desktop);

	UTEST_TRUE("Desktop is well formed", IsWellFormed(Desktop, SpecLODCount));
	UTEST_EQUAL("Desktop takes four LODs", Desktop.SourceLODIndices.Num(), 4);
	UTEST_EQUAL("Desktop raises no issue", AsInt(Desktop.IssueMask()), AsInt(EPVLODTierIssue::None));
	for (int32 EmittedIndex = 0; EmittedIndex < Desktop.SourceLODIndices.Num(); ++EmittedIndex)
	{
		UTEST_EQUAL("Desktop's emitted LOD is its source LOD", Desktop.SourceLODIndices[EmittedIndex], EmittedIndex);
	}

	FPVResolvedLODTier Mobile;
	ResolveTier(MakeRangeTier(1, 4), SpecLODCount, Mobile);

	UTEST_TRUE("Mobile is well formed", IsWellFormed(Mobile, SpecLODCount));
	UTEST_EQUAL("Mobile takes four LODs", Mobile.SourceLODIndices.Num(), 4);
	UTEST_EQUAL("Mobile raises no issue", AsInt(Mobile.IssueMask()), AsInt(EPVLODTierIssue::None));
	UTEST_EQUAL("Mobile's own LOD 0 is source LOD 1, not source LOD 0", Mobile.SourceLODIndices[0], 1);
	for (int32 EmittedIndex = 0; EmittedIndex < Mobile.SourceLODIndices.Num(); ++EmittedIndex)
	{
		UTEST_EQUAL("Mobile's emitted LOD is its source LOD less one", Mobile.SourceLODIndices[EmittedIndex], EmittedIndex + 1);
	}

	return true;
}

PV_LOD_TIER_TEST(NonContiguousCustomSetKeepsItsGaps)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Custom;
	ResolveTier(MakeExplicitTier({0, 2, 4}), SpecLODCount, Custom);

	UTEST_TRUE("Custom is well formed", IsWellFormed(Custom, SpecLODCount));
	UTEST_TRUE("Custom keeps exactly the LODs it listed", IndicesEqual(Custom.SourceLODIndices, {0, 2, 4}));
	UTEST_EQUAL("Custom raises no issue", AsInt(Custom.IssueMask()), AsInt(EPVLODTierIssue::None));

	UTEST_EQUAL("Custom's LOD 1 is source LOD 2", Custom.SourceLODIndices[1], 2);
	UTEST_EQUAL("Custom's LOD 2 is source LOD 4", Custom.SourceLODIndices[2], 4);

	FPVResolvedLODTier Uneven;
	ResolveTier(MakeExplicitTier({0, 1, 4}), SpecLODCount, Uneven);

	UTEST_TRUE("An uneven set is well formed", IsWellFormed(Uneven, SpecLODCount));
	UTEST_TRUE("An uneven set survives", IndicesEqual(Uneven.SourceLODIndices, {0, 1, 4}));
	UTEST_EQUAL("An uneven set raises no issue", AsInt(Uneven.IssueMask()), AsInt(EPVLODTierIssue::None));

	return true;
}

PV_LOD_TIER_TEST(OutOfRangeIndexIsDroppedAndTheTierStillEmits)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Resolved;
	ResolveTier(MakeExplicitTier({0, 7, 2}), SpecLODCount, Resolved);

	UTEST_TRUE("A partly out of range tier is well formed", IsWellFormed(Resolved, SpecLODCount));
	UTEST_TRUE("The survivors are kept", IndicesEqual(Resolved.SourceLODIndices, {0, 2}));
	UTEST_TRUE("A tier with a surviving index still emits", Resolved.ShouldEmit());
	UTEST_EQUAL("The drop is the only issue", AsInt(Resolved.IssueMask()), AsInt(EPVLODTierIssue::IndicesDropped));
	UTEST_EQUAL("The drop produces one warning", Resolved.IssueReports.Num(), 1);
	UTEST_FALSE("The warning carries text", Resolved.IssueReports[0].Text.IsEmpty());

	FPVResolvedLODTier AtCount;
	ResolveTier(MakeExplicitTier({SpecLODCount, 1}), SpecLODCount, AtCount);

	UTEST_TRUE("An index at the LOD count is well formed", IsWellFormed(AtCount, SpecLODCount));
	UTEST_TRUE("An index at the LOD count is dropped", IndicesEqual(AtCount.SourceLODIndices, {1}));
	UTEST_TRUE("Dropping it is reported", AtCount.HasAnyIssue(EPVLODTierIssue::IndicesDropped));

	FPVResolvedLODTier Negative;
	ResolveTier(MakeExplicitTier({-1, 1}), SpecLODCount, Negative);

	UTEST_TRUE("A negative index is well formed", IsWellFormed(Negative, SpecLODCount));
	UTEST_TRUE("A negative index is dropped", IndicesEqual(Negative.SourceLODIndices, {1}));
	UTEST_TRUE("Dropping a negative index is reported", Negative.HasAnyIssue(EPVLODTierIssue::IndicesDropped));

	return true;
}

PV_LOD_TIER_TEST(RangeRunningPastTheLastLODIsClamped)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Resolved;
	ResolveTier(MakeRangeTier(2, 9), SpecLODCount, Resolved);

	UTEST_TRUE("A clamped range is well formed", IsWellFormed(Resolved, SpecLODCount));
	UTEST_TRUE("The range stops at the chain's last LOD", IndicesEqual(Resolved.SourceLODIndices, {2, 3, 4}));
	UTEST_TRUE("A clamped range still emits", Resolved.ShouldEmit());
	UTEST_EQUAL("Clamping is the only issue", AsInt(Resolved.IssueMask()), AsInt(EPVLODTierIssue::LastLODClampedToEnd));
	UTEST_EQUAL("Clamping produces one warning", Resolved.IssueReports.Num(), 1);

	FPVResolvedLODTier Exact;
	ResolveTier(MakeRangeTier(2, SpecLODCount - 1), SpecLODCount, Exact);

	UTEST_TRUE("An exact range is well formed", IsWellFormed(Exact, SpecLODCount));
	UTEST_TRUE("An exact range selects the same LODs", IndicesEqual(Exact.SourceLODIndices, {2, 3, 4}));
	UTEST_EQUAL("An exact range raises no issue", AsInt(Exact.IssueMask()), AsInt(EPVLODTierIssue::None));

	return true;
}

PV_LOD_TIER_TEST(TierWithNothingInRangeDoesNotEmit)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier AllDropped;
	ResolveTier(MakeExplicitTier({5, 9, -3}), SpecLODCount, AllDropped);

	UTEST_TRUE("A wholly out of range tier is well formed", IsWellFormed(AllDropped, SpecLODCount));
	UTEST_EQUAL("Nothing survives", AllDropped.SourceLODIndices.Num(), 0);
	UTEST_FALSE("A tier with no surviving index must not emit", AllDropped.ShouldEmit());
	UTEST_EQUAL("The drops are still reported", AsInt(AllDropped.IssueMask()), AsInt(EPVLODTierIssue::IndicesDropped));

	FPVResolvedLODTier PastEnd;
	ResolveTier(MakeRangeTier(5, 7), SpecLODCount, PastEnd);

	UTEST_TRUE("A range past the chain is well formed", IsWellFormed(PastEnd, SpecLODCount));
	UTEST_EQUAL("A range past the chain selects nothing", PastEnd.SourceLODIndices.Num(), 0);
	UTEST_FALSE("A range past the chain must not emit", PastEnd.ShouldEmit());
	UTEST_EQUAL("Only First LOD is faulted", AsInt(PastEnd.IssueMask()), AsInt(EPVLODTierIssue::FirstLODPastEnd));

	return true;
}

PV_LOD_TIER_TEST(InvertedAndNegativeRangesAreReported)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Inverted;
	ResolveTier(MakeRangeTier(3, 1), SpecLODCount, Inverted);

	UTEST_TRUE("An inverted range is well formed", IsWellFormed(Inverted, SpecLODCount));
	UTEST_EQUAL("An inverted range selects nothing", Inverted.SourceLODIndices.Num(), 0);
	UTEST_FALSE("An inverted range must not emit", Inverted.ShouldEmit());
	UTEST_EQUAL("The inversion is reported", AsInt(Inverted.IssueMask()), AsInt(EPVLODTierIssue::LastLODBeforeFirstLOD));

	FPVResolvedLODTier Remaining;
	ResolveTier(MakeRangeTier(3, 1, true), SpecLODCount, Remaining);

	UTEST_TRUE("An open ended range is well formed", IsWellFormed(Remaining, SpecLODCount));
	UTEST_TRUE("An open ended range ignores Last LOD", IndicesEqual(Remaining.SourceLODIndices, {3, 4}));
	UTEST_EQUAL("An open ended range raises no issue", AsInt(Remaining.IssueMask()), AsInt(EPVLODTierIssue::None));

	FPVResolvedLODTier Negative;
	ResolveTier(MakeRangeTier(-2, 1), SpecLODCount, Negative);

	UTEST_TRUE("A negative First LOD is well formed", IsWellFormed(Negative, SpecLODCount));
	UTEST_TRUE("A negative First LOD starts at LOD 0", IndicesEqual(Negative.SourceLODIndices, {0, 1}));
	UTEST_EQUAL("Raising it is reported", AsInt(Negative.IssueMask()), AsInt(EPVLODTierIssue::FirstLODClampedToZero));

	return true;
}

PV_LOD_TIER_TEST(DuplicateIndicesAreTakenOnce)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Resolved;
	ResolveTier(MakeExplicitTier({1, 1, 2, 2, 2}), SpecLODCount, Resolved);

	UTEST_TRUE("A repeating tier is well formed", IsWellFormed(Resolved, SpecLODCount));
	UTEST_TRUE("Each LOD is taken once", IndicesEqual(Resolved.SourceLODIndices, {1, 2}));
	UTEST_TRUE("A repeating tier still emits", Resolved.ShouldEmit());

	UTEST_EQUAL("Only the repeats are faulted", AsInt(Resolved.IssueMask()), AsInt(EPVLODTierIssue::DuplicateIndicesRemoved));
	UTEST_EQUAL("The repeats produce one warning", Resolved.IssueReports.Num(), 1);

	FPVResolvedLODTier Repeated;
	ResolveTier(MakeExplicitTier({4, 4, 4}), SpecLODCount, Repeated);

	UTEST_TRUE("A wholly repeating tier is well formed", IsWellFormed(Repeated, SpecLODCount));
	UTEST_TRUE("It collapses to one LOD", IndicesEqual(Repeated.SourceLODIndices, {4}));
	UTEST_TRUE("It still emits", Repeated.ShouldEmit());

	return true;
}

PV_LOD_TIER_TEST(UnsortedIndicesComeOutAscending)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Resolved;
	ResolveTier(MakeExplicitTier({4, 0, 2}), SpecLODCount, Resolved);

	UTEST_TRUE("An unsorted tier is well formed", IsWellFormed(Resolved, SpecLODCount));
	UTEST_TRUE("The selection is ascending whatever the order listed", IndicesEqual(Resolved.SourceLODIndices, {0, 2, 4}));
	UTEST_EQUAL("Only the reordering is faulted", AsInt(Resolved.IssueMask()), AsInt(EPVLODTierIssue::IndicesSorted));

	FPVResolvedLODTier Descending;
	ResolveTier(MakeExplicitTier({2, 0}), SpecLODCount, Descending);

	UTEST_TRUE("A descending tier is well formed", IsWellFormed(Descending, SpecLODCount));
	UTEST_TRUE("It comes out ascending", IndicesEqual(Descending.SourceLODIndices, {0, 2}));
	UTEST_EQUAL("Its own LOD 0 is the lowest source index it listed", Descending.SourceLODIndices[0], 0);

	FPVResolvedLODTier Everything;
	ResolveTier(MakeExplicitTier({4, 0, 4, 9}), SpecLODCount, Everything);

	UTEST_TRUE("A tier raising every issue is well formed", IsWellFormed(Everything, SpecLODCount));
	UTEST_TRUE("It still emits its survivors", IndicesEqual(Everything.SourceLODIndices, {0, 4}));
	UTEST_TRUE("The drop is reported", Everything.HasAnyIssue(EPVLODTierIssue::IndicesDropped));
	UTEST_TRUE("The reordering is reported", Everything.HasAnyIssue(EPVLODTierIssue::IndicesSorted));
	UTEST_TRUE("The repeat is reported", Everything.HasAnyIssue(EPVLODTierIssue::DuplicateIndicesRemoved));
	UTEST_EQUAL("Three issues produce three warnings", Everything.IssueReports.Num(), 3);

	return true;
}

PV_LOD_TIER_TEST(IncludeAllRemainingLODsTracksTheChainLength)
{
	using namespace PVLODTierTests;

	const FPVLODTier Tier = MakeRangeTier(1, 0, true);

	FPVResolvedLODTier Short;
	ResolveTier(Tier, 3, Short);

	UTEST_TRUE("A short chain is well formed", IsWellFormed(Short, 3));
	UTEST_TRUE("It takes everything after LOD 0 of a three LOD chain", IndicesEqual(Short.SourceLODIndices, {1, 2}));
	UTEST_EQUAL("A short chain raises no issue", AsInt(Short.IssueMask()), AsInt(EPVLODTierIssue::None));

	FPVResolvedLODTier Long;
	ResolveTier(Tier, 7, Long);

	UTEST_TRUE("A long chain is well formed", IsWellFormed(Long, 7));
	UTEST_TRUE("It takes everything after LOD 0 of a seven LOD chain", IndicesEqual(Long.SourceLODIndices, {1, 2, 3, 4, 5, 6}));
	UTEST_EQUAL("A long chain raises no issue", AsInt(Long.IssueMask()), AsInt(EPVLODTierIssue::None));

	FPVResolvedLODTier Single;
	ResolveTier(Tier, 1, Single);

	UTEST_TRUE("A one LOD chain is well formed", IsWellFormed(Single, 1));
	UTEST_EQUAL("A one LOD chain leaves this tier nothing", Single.SourceLODIndices.Num(), 0);
	UTEST_FALSE("A tier that outruns the chain must not emit", Single.ShouldEmit());
	UTEST_EQUAL("Outrunning the chain is reported", AsInt(Single.IssueMask()), AsInt(EPVLODTierIssue::FirstLODPastEnd));

	return true;
}

PV_LOD_TIER_TEST(EmptyIncomingChainResolvesToAnEmptyTier)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Range;
	ResolveTier(MakeRangeTier(0, 3), 0, Range);

	UTEST_TRUE("A range against an empty chain is well formed", IsWellFormed(Range, 0));
	UTEST_EQUAL("A range against an empty chain selects nothing", Range.SourceLODIndices.Num(), 0);
	UTEST_FALSE("It must not emit", Range.ShouldEmit());
	UTEST_EQUAL("It raises no issue", AsInt(Range.IssueMask()), AsInt(EPVLODTierIssue::None));
	UTEST_EQUAL("It produces no diagnostics", Range.IssueReports.Num(), 0);

	FPVResolvedLODTier Remaining;
	ResolveTier(MakeRangeTier(0, 0, true), 0, Remaining);

	UTEST_EQUAL("An open ended range against an empty chain selects nothing", Remaining.SourceLODIndices.Num(), 0);
	UTEST_EQUAL("It produces no diagnostics", Remaining.IssueReports.Num(), 0);

	FPVResolvedLODTier Explicit;
	ResolveTier(MakeExplicitTier({0, 1}), 0, Explicit);

	UTEST_EQUAL("An explicit tier against an empty chain selects nothing", Explicit.SourceLODIndices.Num(), 0);
	UTEST_FALSE("It must not emit", Explicit.ShouldEmit());
	UTEST_EQUAL("It produces no diagnostics", Explicit.IssueReports.Num(), 0);

	FPVResolvedLODTier NegativeCount;
	ResolveTier(MakeRangeTier(0, 3), -1, NegativeCount);

	UTEST_EQUAL("A negative LOD count selects nothing", NegativeCount.SourceLODIndices.Num(), 0);

	return true;
}

PV_LOD_TIER_TEST(ResolvingReusesOneResultAcrossTiers)
{
	using namespace PVLODTierTests;

	FPVResolvedLODTier Resolved;
	ResolveTier(MakeExplicitTier({4, 0, 9}), SpecLODCount, Resolved);

	UTEST_TRUE("The first tier reports something", Resolved.IssueReports.Num() > 0);

	ResolveTier(MakeRangeTier(0, 1), SpecLODCount, Resolved);

	UTEST_TRUE("The second tier is well formed", IsWellFormed(Resolved, SpecLODCount));
	UTEST_TRUE("The second tier's selection replaces the first's", IndicesEqual(Resolved.SourceLODIndices, {0, 1}));
	UTEST_EQUAL("The first tier's issues do not carry over", AsInt(Resolved.IssueMask()), AsInt(EPVLODTierIssue::None));
	UTEST_EQUAL("The first tier's warnings do not carry over", Resolved.IssueReports.Num(), 0);

	return true;
}

PV_LOD_TIER_TEST(TierPinLabelsAreStableAndDistinct)
{
	using namespace PVLODTierTests;

	UTEST_EQUAL("The pin cap is eight", PV::Pins::MaxTierPins, 8);
	UTEST_EQUAL("The first tier's pin is one based", PV::Pins::MakeTierPinLabel(0).ToString(), FString(TEXT("Tier 1")));
	UTEST_EQUAL("The second tier's pin follows it", PV::Pins::MakeTierPinLabel(1).ToString(), FString(TEXT("Tier 2")));
	UTEST_EQUAL("The last tier's pin closes the range",
		PV::Pins::MakeTierPinLabel(PV::Pins::MaxTierPins - 1).ToString(), FString(TEXT("Tier 8")));

	TSet<FName> Labels;
	for (int32 TierIndex = 0; TierIndex < PV::Pins::MaxTierPins; ++TierIndex)
	{
		const FName Label = PV::Pins::MakeTierPinLabel(TierIndex);

		UTEST_FALSE("A pin label is never empty", Label.IsNone());
		UTEST_EQUAL("Resolving the same index twice gives the same label", Label, PV::Pins::MakeTierPinLabel(TierIndex));

		bool bAlreadyPresent = false;
		Labels.Add(Label, &bAlreadyPresent);
		UTEST_FALSE("No two tiers share a pin label", bAlreadyPresent);
	}

	return true;
}

#undef PV_LOD_TIER_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
