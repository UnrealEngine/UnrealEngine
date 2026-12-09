// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVLODTier.h"

#include "Algo/Unique.h"

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "PVLODTier"

namespace PV::LOD::Private
{
	static void ReportIssue(FPVResolvedLODTier& OutResolved, const EPVLODTierIssue InIssue, FText&& InDiagnostic)
	{
		OutResolved.IssueReports.Emplace(FPVLODTierIssueReport{.Issue = InIssue, .Text = MoveTemp(InDiagnostic)});
	}

	static FText DescribeIndices(const TConstArrayView<int32> InIndices)
	{
		return FText::FromString(FString::JoinBy(InIndices, TEXT(", "),
			[](const int32 InIndex)
				{
					return FString::FromInt(InIndex);
				}));
	}

	static bool IsAnyIndexOutOfOrder(const TConstArrayView<int32> InIndices)
	{
		for (int32 Index = 1; Index < InIndices.Num(); ++Index)
		{
			if (InIndices[Index] < InIndices[Index - 1])
			{
				return true;
			}
		}

		return false;
	}

	static void ResolveRange(const FPVLODTier& InTier, const int32 InLastSourceLOD, const FText& InTierName,
	                         FPVResolvedLODTier& OutResolved)
	{
		int32 FirstLOD = InTier.FirstLOD;
		if (FirstLOD < 0)
		{
			ReportIssue(OutResolved, EPVLODTierIssue::FirstLODClampedToZero, FText::Format(
				LOCTEXT("FirstLODClampedToZero", "Tier '{0}': First LOD {1} is negative and was raised to 0."),
				InTierName, FirstLOD));

			FirstLOD = 0;
		}

		if (FirstLOD > InLastSourceLOD)
		{
			ReportIssue(OutResolved, EPVLODTierIssue::FirstLODPastEnd, FText::Format(
				LOCTEXT("FirstLODPastEnd",
					"Tier '{0}': First LOD {1} is past the incoming chain's last LOD ({2}), so the tier selects nothing and is skipped."),
				InTierName, FirstLOD, InLastSourceLOD));

			return;
		}

		int32 LastLOD = InLastSourceLOD;
		if (!InTier.bIncludeAllRemainingLODs)
		{
			LastLOD = InTier.LastLOD;
			if (LastLOD < FirstLOD)
			{
				ReportIssue(OutResolved, EPVLODTierIssue::LastLODBeforeFirstLOD, FText::Format(
					LOCTEXT("LastLODBeforeFirstLOD",
						"Tier '{0}': Last LOD {1} is before First LOD {2}, so the tier selects nothing and is skipped."),
					InTierName, LastLOD, FirstLOD));

				return;
			}

			if (LastLOD > InLastSourceLOD)
			{
				ReportIssue(OutResolved, EPVLODTierIssue::LastLODClampedToEnd, FText::Format(
					LOCTEXT("LastLODClampedToEnd",
						"Tier '{0}': Last LOD {1} is past the incoming chain's last LOD ({2}) and was clamped to it."),
					InTierName, LastLOD, InLastSourceLOD));

				LastLOD = InLastSourceLOD;
			}
		}

		OutResolved.SourceLODIndices.Reserve(LastLOD - FirstLOD + 1);
		for (int32 SourceLOD = FirstLOD; SourceLOD <= LastLOD; ++SourceLOD)
		{
			OutResolved.SourceLODIndices.Add(SourceLOD);
		}
	}

	static void ResolveExplicit(const FPVLODTier& InTier, const int32 InLastSourceLOD, const FText& InTierName,
	                            FPVResolvedLODTier& OutResolved)
	{
		TArray<int32, TInlineAllocator<8>> DroppedIndices;

		OutResolved.SourceLODIndices.Reserve(InTier.LODIndices.Num());
		for (const int32 SourceLOD : InTier.LODIndices)
		{
			if (SourceLOD < 0 || SourceLOD > InLastSourceLOD)
			{
				DroppedIndices.Add(SourceLOD);
				continue;
			}

			OutResolved.SourceLODIndices.Add(SourceLOD);
		}

		if (!DroppedIndices.IsEmpty())
		{
			ReportIssue(OutResolved, EPVLODTierIssue::IndicesDropped, FText::Format(
				LOCTEXT("IndicesDropped",
					"Tier '{0}': dropped LOD indices {1}, which the incoming chain does not have - it runs from LOD 0 to LOD {2}."),
				InTierName, DescribeIndices(DroppedIndices), InLastSourceLOD));
		}

		if (IsAnyIndexOutOfOrder(OutResolved.SourceLODIndices))
		{
			ReportIssue(OutResolved, EPVLODTierIssue::IndicesSorted, FText::Format(
				LOCTEXT("IndicesSorted",
					"Tier '{0}': the LOD indices are not ascending and were sorted, so this tier's LODs are not ordered as listed. "
					"A LOD chain gets coarser with every step from LOD 0 on, and only an ascending selection keeps this tier's "
					"own LODs in that order."),
				InTierName));
		}

		OutResolved.SourceLODIndices.Sort();

		const int32 NumSelected = OutResolved.SourceLODIndices.Num();
		OutResolved.SourceLODIndices.SetNum(Algo::Unique(OutResolved.SourceLODIndices), EAllowShrinking::No);

		const int32 NumDuplicates = NumSelected - OutResolved.SourceLODIndices.Num();
		if (NumDuplicates > 0)
		{
			ReportIssue(OutResolved, EPVLODTierIssue::DuplicateIndicesRemoved, FText::Format(
				LOCTEXT("DuplicateIndicesRemoved",
					"Tier '{0}': dropped {1} repeated entries from the LOD indices, since a tier takes each LOD only once."),
				InTierName, NumDuplicates));
		}
	}
}

bool FPVResolvedLODTier::ShouldEmit() const
{
	return !SourceLODIndices.IsEmpty();
}

EPVLODTierIssue FPVResolvedLODTier::IssueMask() const
{
	EPVLODTierIssue Mask = EPVLODTierIssue::None;
	for (const FPVLODTierIssueReport& Report : IssueReports)
	{
		Mask |= Report.Issue;
	}

	return Mask;
}

bool FPVResolvedLODTier::HasAnyIssue(const EPVLODTierIssue InIssues) const
{
	return EnumHasAnyFlags(IssueMask(), InIssues);
}

void FPVResolvedLODTier::Reset()
{
	SourceLODIndices.Reset();
	IssueReports.Reset();
}

void PV::LOD::ResolveTier(const FPVLODTier& InTier, const int32 InSourceLODCount, FPVResolvedLODTier& OutResolved)
{
	using namespace PV::LOD::Private;

	OutResolved.Reset();

	if (InSourceLODCount <= 0)
	{
		return;
	}

	const FText TierName = FText::FromName(InTier.TierName);
	const int32 LastSourceLOD = InSourceLODCount - 1;

	if (InTier.SelectionMode == EPVLODTierSelectionMode::Range)
	{
		ResolveRange(InTier, LastSourceLOD, TierName, OutResolved);
	}
	else
	{
		ResolveExplicit(InTier, LastSourceLOD, TierName, OutResolved);
	}
}

#undef LOCTEXT_NAMESPACE
