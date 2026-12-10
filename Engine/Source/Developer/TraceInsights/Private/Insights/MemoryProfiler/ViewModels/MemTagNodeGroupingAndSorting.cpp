// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MemTagNodeGroupingAndSorting.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TableColumn.h"

// Sort by name (ascending).
#define INSIGHTS_DEFAULT_SORTING_NODES(A, B) return (A->GetDisplayName().CompareTo(B->GetDisplayName()) < 0);
//#define INSIGHTS_DEFAULT_SORTING_NODES(A, B) return A->GetDefaultSortOrder() < B->GetDefaultSortOrder();

#define LOCTEXT_NAMESPACE "UE::Insights::MemoryProfiler::FMemTagNode"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// Sorting by Tracker(s)
////////////////////////////////////////////////////////////////////////////////////////////////////

FMemTagNodeSortingByTracker::FMemTagNodeSortingByTracker(TSharedRef<FTableColumn> InColumnRef)
	: FTableCellValueSorter(
		FName(TEXT("ByTracker")),
		LOCTEXT("Sorting_ByTracker_Name", "By Tracker"),
		LOCTEXT("Sorting_ByTracker_Title", "Sort By Tracker"),
		LOCTEXT("Sorting_ByTracker_Desc", "Sort by memory tracker."),
		InColumnRef)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagNodeSortingByTracker::Sort(TArray<FBaseTreeNodePtr>& NodesToSort, ESortMode SortMode) const
{
	if (SortMode == ESortMode::Ascending)
	{
		NodesToSort.Sort([this](const FBaseTreeNodePtr& A, const FBaseTreeNodePtr& B) -> bool
		{
			if (ShouldCancelSort())
			{
				return CancelSort();
			}

			if (!A.IsValid())
			{
				return false;
			}

			if (!B.IsValid())
			{
				return true;
			}

			if (A->IsGroup() != B->IsGroup())
			{
				return A->IsGroup();
			}

			if (!A->Is<FMemTagNode>())
			{
				return false;
			}
			const FMemTagNode& MemTagNodeA = A->As<FMemTagNode>();

			if (!B->Is<FMemTagNode>())
			{
				return true;
			}
			const FMemTagNode& MemTagNodeB = B->As<FMemTagNode>();

			if (MemTagNodeA.GetMemTrackerId() == MemTagNodeB.GetMemTrackerId())
			{
				INSIGHTS_DEFAULT_SORTING_NODES(A, B)
			}
			else
			{
				// Sort by trackers (ascending).
				return int32(MemTagNodeA.GetMemTrackerId()) < int32(MemTagNodeB.GetMemTrackerId());
			}
		});
	}
	else // if (SortMode == ESortMode::Descending)
	{
		NodesToSort.Sort([this](const FBaseTreeNodePtr& A, const FBaseTreeNodePtr& B) -> bool
		{
			if (ShouldCancelSort())
			{
				return CancelSort();
			}

			if (!A.IsValid())
			{
				return false;
			}

			if (!B.IsValid())
			{
				return true;
			}

			if (A->IsGroup() != B->IsGroup())
			{
				return A->IsGroup();
			}

			if (!A->Is<FMemTagNode>())
			{
				return false;
			}
			const FMemTagNode& MemTagNodeA = A->As<FMemTagNode>();

			if (!B->Is<FMemTagNode>())
			{
				return true;
			}
			const FMemTagNode& MemTagNodeB = B->As<FMemTagNode>();

			if (MemTagNodeA.GetMemTrackerId() == MemTagNodeB.GetMemTrackerId())
			{
				INSIGHTS_DEFAULT_SORTING_NODES(A, B)
			}
			else
			{
				// Sort by trackers (descending).
				return int32(MemTagNodeB.GetMemTrackerId()) < int32(MemTagNodeA.GetMemTrackerId());
			}
		});
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler

#undef LOCTEXT_NAMESPACE
#undef INSIGHTS_DEFAULT_SORTING_NODES
