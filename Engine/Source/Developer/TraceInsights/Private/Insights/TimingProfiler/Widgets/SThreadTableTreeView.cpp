// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SThreadTableTreeView.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Threads.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TreeNodeGrouping.h"

// TraceInsights
#include "Insights/TimingProfiler/TimingProfilerManager.h"
#include "Insights/TimingProfiler/Tracks/CpuTimingTrack.h"
#include "Insights/TimingProfiler/ViewModels/ThreadNode.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTimingSharedState.h"
#include "Insights/TimingProfiler/Widgets/STimingProfilerWindow.h"
#include "Insights/Widgets/STimingView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::SThreadTableTreeView"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

SThreadTableTreeView::SThreadTableTreeView()
{
	bRunInAsyncMode = true;

	bAllowPartialDepthExpansion = true;
	MaxNodesToAutoExpand = 100;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SThreadTableTreeView::~SThreadTableTreeView()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SThreadTableTreeView::Construct(const FArguments& InArgs, TSharedPtr<FThreadTable> InTablePtr)
{
	ConstructWidget(InTablePtr);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SThreadTableTreeView::Reset()
{
	LastThreadProviderModCount = 0;
	NextTimestamp = 0;

	STableTreeView::Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SThreadTableTreeView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	STableTreeView::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// We need to check if the list of threads has changed.
	// But, ensure we do not check too often.
	uint64 Time = FPlatformTime::Cycles64();
	if (Time > NextTimestamp && !bIsUpdateRunning)
	{
		RebuildTree(false);

		const uint64 WaitTime = static_cast<uint64>(3.0 / FPlatformTime::GetSecondsPerCycle64()); // 3 seconds
		NextTimestamp = Time + WaitTime;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SThreadTableTreeView::RebuildTree(bool bResync)
{
	TSharedPtr<FThreadTable> ThreadTable = GetThreadTable();

	if (!Session.IsValid())
	{
		if (bResync)
		{
			StopAllTableDataTasks();

			LastThreadProviderModCount = 0;
			TableRowNodes.Empty();

			UpdateTree();
			TreeView->RebuildList();
		}
		return;
	}

	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
		const TraceServices::IThreadProvider& ThreadProvider = TraceServices::ReadThreadProvider(*Session.Get());
		const uint64 ModCount = ThreadProvider.GetModCount();
		if (!bResync && ModCount == LastThreadProviderModCount)
		{
			return;
		}
		LastThreadProviderModCount = ModCount;
	}

	StopAllTableDataTasks();

	TableRowNodes.Empty();

	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
		const TraceServices::IThreadProvider& ThreadProvider = TraceServices::ReadThreadProvider(*Session.Get());

		TArray<FTableTreeNodePtr>* Nodes = &TableRowNodes;
		ThreadProvider.EnumerateThreads(
			[&ThreadTable, Nodes]
			(const TraceServices::FThreadInfo& ThreadInfo)
			{
				TSharedPtr<FThreadNode> NodePtr = MakeShared<FThreadNode>(ThreadTable, Nodes->Num(), ThreadInfo);
				Nodes->Add(NodePtr);
			});
	}

	UpdateTree();
	TreeView->RebuildList();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SThreadTableTreeView::InternalCreateGroupings()
{
	STableTreeView::InternalCreateGroupings();

	AvailableGroupings.RemoveAll(
		[](TSharedPtr<FTreeNodeGrouping>& Grouping)
		{
			if (Grouping->Is<FTreeNodeGroupingByUniqueValue>())
			{
				const FName ColumnId = Grouping->As<FTreeNodeGroupingByUniqueValue>().GetColumnId();
				if (ColumnId == FThreadTableColumns::IdColumnId ||
					ColumnId == FThreadTableColumns::TrackVisibilityColumnId)
				{
					return true;
				}
			}
			else if (Grouping->Is<FTreeNodeGroupingByPathBreakdown>())
			{
				return true;
			}
			return false;
		});

	// Adds the "All" group.
	if (AvailableGroupings.Num() > 0 && AvailableGroupings[0]->Is<FTreeNodeGroupingFlat>())
	{
		CurrentGroupings.Add(AvailableGroupings[0]);
	}

	// Group by thread group, by default.
	const TSharedPtr<FTreeNodeGrouping>* ByGroupGrouping = AvailableGroupings.FindByPredicate(
		[](TSharedPtr<FTreeNodeGrouping>& Grouping)
		{
			return Grouping->Is<FTreeNodeGroupingByUniqueValue>() &&
				   Grouping->As<FTreeNodeGroupingByUniqueValue>().GetColumnId() == FThreadTableColumns::GroupColumnId;
		});
	if (ByGroupGrouping)
	{
		CurrentGroupings.Add(*ByGroupGrouping);
		HideColumn(FThreadTableColumns::GroupColumnId);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SThreadTableTreeView::SetTracksVisibilityForSelection(bool bVisibility)
{
	TArray<FTableTreeNodePtr> SelectedNodes;
	TreeView->GetSelectedItems(SelectedNodes);
	if (SelectedNodes.Num() > 0)
	{
		SetTracksVisibilityForNodes(SelectedNodes, bVisibility);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SThreadTableTreeView::SetTracksVisibilityForNodes(const TArray<FTableTreeNodePtr>& Nodes, bool bVisibility)
{
	TSharedPtr<STimingProfilerWindow> Window = FTimingProfilerManager::Get()->GetProfilerWindow();
	if (!Window.IsValid())
	{
		return;
	}

	TSharedPtr<STimingView> TimingView = Window->GetTimingView();
	if (!TimingView.IsValid())
	{
		return;
	}

	TSharedPtr<FThreadTimingSharedState> SharedState = TimingView->GetThreadTimingSharedState();
	if (!SharedState.IsValid())
	{
		return;
	}

	bool bTrackVisibilityChanged = false;

	for (FTableTreeNodePtr Node : Nodes)
	{
		if (Node->Is<FThreadNode>())
		{
			FThreadNode& ThreadNode = Node->As<FThreadNode>();

			TSharedPtr<FCpuTimingTrack> Track = SharedState->GetCpuTrack(ThreadNode.GetThreadId());
			if (Track.IsValid() &&
				Track->IsVisible() != bVisibility)
			{
				Track->SetVisibilityFlag(bVisibility);
				bTrackVisibilityChanged = true;
			}
		}
		else if (Node->IsGroup())
		{
			const TArray<FBaseTreeNodePtr>& GroupChildren = Node->GetFilteredChildren();
			if (GroupChildren.Num() > 0)
			{
				TArray<FTableTreeNodePtr> GroupChildrenNodes;
				for (const FBaseTreeNodePtr& ChildPtr : GroupChildren)
				{
					check(ChildPtr->Is<FTableTreeNode>());
					const FTableTreeNodePtr& NodePtr = StaticCastSharedPtr<FTableTreeNode>(ChildPtr);
					GroupChildrenNodes.Add(NodePtr);
				}
				SetTracksVisibilityForNodes(GroupChildrenNodes, bVisibility);
			}
		}
	}

	if (bTrackVisibilityChanged)
	{
		TimingView->HandleTrackVisibilityChanged();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler

#undef LOCTEXT_NAMESPACE
