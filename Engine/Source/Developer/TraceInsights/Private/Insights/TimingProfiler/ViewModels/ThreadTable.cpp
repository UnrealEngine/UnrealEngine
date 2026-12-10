// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ThreadTable.h"

#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TableCellValue.h"
#include "InsightsCore/Table/ViewModels/TableCellValueFormatter.h"
#include "InsightsCore/Table/ViewModels/TableCellValueGetter.h"
#include "InsightsCore/Table/ViewModels/TableCellValueSorter.h"
#include "InsightsCore/Table/ViewModels/TableColumn.h"

// TraceInsights
#include "Insights/TimingProfiler/TimingProfilerManager.h"
#include "Insights/TimingProfiler/Tracks/CpuTimingTrack.h"
#include "Insights/TimingProfiler/ViewModels/ThreadNode.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTimingSharedState.h"
#include "Insights/TimingProfiler/Widgets/SThreadTableTreeView.h"
#include "Insights/TimingProfiler/Widgets/STimingProfilerWindow.h"
#include "Insights/Widgets/STimingView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::FThreadTable"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// Column identifiers

const FName FThreadTableColumns::IdColumnId(TEXT("Id"));
const FName FThreadTableColumns::SystemIdColumnId(TEXT("SystemId"));
const FName FThreadTableColumns::NameColumnId(TEXT("Name"));
const FName FThreadTableColumns::GroupColumnId(TEXT("Group"));
const FName FThreadTableColumns::PriorityColumnId(TEXT("Priority"));
const FName FThreadTableColumns::TrackVisibilityColumnId(TEXT("TrackVisibility"));

////////////////////////////////////////////////////////////////////////////////////////////////////

typedef TOptional<FTableCellValue> (*ThreadFieldGetter) (const FTableColumn&, const FThreadNode&);

template<ThreadFieldGetter Getter>
class FThreadColumnValueGetter : public FTableCellValueGetter
{
public:
	virtual const TOptional<FTableCellValue> GetValue(const FTableColumn& Column, const FBaseTreeNode& Node) const override
	{
		if (Node.IsGroup())
		{
			const FTableTreeNode& NodePtr = static_cast<const FTableTreeNode&>(Node);
			if (NodePtr.HasAggregatedValue(Column.GetId()))
			{
				return NodePtr.GetAggregatedValue(Column.GetId());
			}
		}
		else //if (Node->Is<FThreadNode>())
		{
			const FThreadNode& ThreadNode = static_cast<const FThreadNode&>(Node);
			return Getter(Column, ThreadNode);
		}

		return TOptional<FTableCellValue>();
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct DefaultThreadFieldGetterFuncts
{
	static TOptional<FTableCellValue> GetId(const FTableColumn& Column, const FThreadNode& Node)
	{
		return FTableCellValue((int64)Node.GetThreadId());
	}

	static TOptional<FTableCellValue> GetSystemId(const FTableColumn& Column, const FThreadNode& Node)
	{
		return FTableCellValue((int64)Node.GetThreadSystemId());
	}

	static TOptional<FTableCellValue> GetName(const FTableColumn& Column, const FThreadNode& Node)
	{
		if (Node.GetThreadName() == nullptr)
		{
			return TOptional<FTableCellValue>();
		}
		return FTableCellValue(Node.GetThreadName());
	}

	static TOptional<FTableCellValue> GetGroupName(const FTableColumn& Column, const FThreadNode& Node)
	{
		if (Node.GetThreadGroupName() == nullptr)
		{
			return TOptional<FTableCellValue>();
		}
		return FTableCellValue(Node.GetThreadGroupName());
	}

	static TOptional<FTableCellValue> GetPriority(const FTableColumn& Column, const FThreadNode& Node)
	{
		return FTableCellValue((int64)Node.GetThreadPriority());
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// FThreadTable
////////////////////////////////////////////////////////////////////////////////////////////////////

FThreadTable::FThreadTable()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FThreadTable::~FThreadTable()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FThreadTable::Reset()
{
	FTable::Reset();

	AddDefaultColumns();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FThreadTable::AddDefaultColumns()
{
	// Hierarchy Column
	{
		const int32 HierarchyColumnIndex = -1;
		const TCHAR* HierarchyColumnName = nullptr;
		AddHierarchyColumn(HierarchyColumnIndex, HierarchyColumnName);

		FTableColumn& HierarchyColumn = *GetColumns()[0];
		HierarchyColumn.SetInitialWidth(200.0f);
		HierarchyColumn.SetShortName(LOCTEXT("HierarchyColumnName", "Threads"));
		HierarchyColumn.SetTitleName(LOCTEXT("HierarchyColumnTitle", "Thread Hierarchy"));
		HierarchyColumn.SetDescription(LOCTEXT("HierarchyColumnDesc", "Hierarchy of the thread's tree"));
	}

	int32 ColumnIndex = 0;
	AddIdColumn(ColumnIndex++);
	AddSystemIdColumn(ColumnIndex++);
	AddNameColumn(ColumnIndex++);
	AddGroupColumn(ColumnIndex++);
	AddPriorityColumn(ColumnIndex++);
	AddTrackVisibilityColumn(ColumnIndex++);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Id Column

void FThreadTable::AddIdColumn(int32 ColumnIndex)
{
	TSharedRef<FTableColumn> ColumnRef = MakeShared<FTableColumn>(FThreadTableColumns::IdColumnId);
	FTableColumn& Column = *ColumnRef;

	Column.SetIndex(ColumnIndex);

	Column.SetShortName(LOCTEXT("IdColumnName", "Id"));
	Column.SetTitleName(LOCTEXT("IdColumnTitle", "Thread Id"));
	Column.SetDescription(LOCTEXT("IdColumnDesc", "The id of the thread."));

	Column.SetFlags(ETableColumnFlags::CanBeHidden | ETableColumnFlags::CanBeFiltered);

	Column.SetHorizontalAlignment(HAlign_Right);
	Column.SetInitialWidth(60.0f);

	Column.SetDataType(ETableCellDataType::Int64);

	TSharedRef<ITableCellValueGetter> Getter = MakeShared<FThreadColumnValueGetter<DefaultThreadFieldGetterFuncts::GetId>>();
	Column.SetValueGetter(Getter);

	class FThreadIdValueFormatter : public FTableCellValueFormatter
	{
	public:
		virtual FText FormatValue(const TOptional<FTableCellValue>& InValue) const override
		{
			if (InValue.IsSet())
			{
				const uint32 ThreadId = static_cast<uint32>(InValue.GetValue().Int64);
				// Handle the fake thread ids registered by analysis of CsvProfiler Minimal Trace.
				// See Engine\Source\Developer\TraceServices\Private\Analyzers\CsvProfilerMinTraceAnalysis.cpp
				if ((ThreadId & 0xF0000000) == 0xF0000000)
				{
					return FText::FromString(FString::Printf(TEXT("%u"), ThreadId & 0x0FFFFFFF));
				}
				else if (ThreadId > 0xFFFF)
				{
					return FText::FromString(FString::Printf(TEXT("0x%X"), ThreadId));
				}
				else
				{
					return FText::FromString(FString::Printf(TEXT("%u"), ThreadId));
				}
			}
			return FText::GetEmpty();
		}
		virtual FText FormatValueForTooltip(const TOptional<FTableCellValue>& InValue) const override
		{
			if (InValue.IsSet())
			{
				const uint32 ThreadId = static_cast<uint32>(InValue.GetValue().Int64);

				// Handle the fake thread ids registered by analysis of CsvProfiler Minimal Trace.
				// See Engine\Source\Developer\TraceServices\Private\Analyzers\CsvProfilerMinTraceAnalysis.cpp
				if ((ThreadId & 0xF0000000) == 0xF0000000)
				{
					return FText::FromString(FString::Printf(TEXT("%u (*)"), ThreadId & 0x0FFFFFFF));
				}
				else if (ThreadId > 0xFFFF)
				{
					return FText::FromString(FString::Printf(TEXT("%u (0x%X)"), ThreadId, ThreadId));
				}
				else
				{
					return FText::FromString(FString::Printf(TEXT("%u"), ThreadId));
				}
			}
			return FText::GetEmpty();
		}
	};

	TSharedRef<ITableCellValueFormatter> Formatter = MakeShared<FThreadIdValueFormatter>();
	Column.SetValueFormatter(Formatter);

	TSharedRef<ITableCellValueSorter> Sorter = MakeShared<FSorterByInt64Value>(ColumnRef);
	Column.SetValueSorter(Sorter);

	AddColumn(ColumnRef);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// System Id Column

void FThreadTable::AddSystemIdColumn(int32 ColumnIndex)
{
	TSharedRef<FTableColumn> ColumnRef = MakeShared<FTableColumn>(FThreadTableColumns::SystemIdColumnId);
	FTableColumn& Column = *ColumnRef;

	Column.SetIndex(ColumnIndex);

	Column.SetShortName(LOCTEXT("SystemIdColumnName", "SystemId"));
	Column.SetTitleName(LOCTEXT("SystemIdColumnTitle", "System Id"));
	Column.SetDescription(LOCTEXT("SystemIdColumnDesc", "The system id of the thread."));

	Column.SetFlags(ETableColumnFlags::CanBeHidden | ETableColumnFlags::CanBeFiltered);

	Column.SetHorizontalAlignment(HAlign_Right);
	Column.SetInitialWidth(60.0f);

	Column.SetDataType(ETableCellDataType::Int64);

	TSharedRef<ITableCellValueGetter> Getter = MakeShared<FThreadColumnValueGetter<DefaultThreadFieldGetterFuncts::GetSystemId>>();
	Column.SetValueGetter(Getter);

	class FThreadSystemIdValueFormatter : public FTableCellValueFormatter
	{
	public:
		virtual FText FormatValue(const TOptional<FTableCellValue>& InValue) const override
		{
			if (InValue.IsSet())
			{
				const uint32 ThreadSystemId = static_cast<uint32>(InValue.GetValue().Int64);
				if (ThreadSystemId == 0)
				{
					return FText::FromString(TEXT("0"));
				}
				else
				{
					return FText::FromString(FString::Printf(TEXT("0x%X"), ThreadSystemId));
				}
			}
			return FText::GetEmpty();
		}
		virtual FText FormatValueForTooltip(const TOptional<FTableCellValue>& InValue) const override
		{
			if (InValue.IsSet())
			{
				const uint32 ThreadSystemId = static_cast<uint32>(InValue.GetValue().Int64);
				if (ThreadSystemId == 0)
				{
					return FText::FromString(TEXT("0"));
				}
				else
				{
					return FText::FromString(FString::Printf(TEXT("0x%X (%u)"), ThreadSystemId, ThreadSystemId));
				}
			}
			return FText::GetEmpty();
		}
	};

	TSharedRef<ITableCellValueFormatter> Formatter = MakeShared<FThreadSystemIdValueFormatter>();
	Column.SetValueFormatter(Formatter);

	TSharedRef<ITableCellValueSorter> Sorter = MakeShared<FSorterByInt64Value>(ColumnRef);
	Column.SetValueSorter(Sorter);

	AddColumn(ColumnRef);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Name Column

void FThreadTable::AddNameColumn(int32 ColumnIndex)
{
	TSharedRef<FTableColumn> ColumnRef = MakeShared<FTableColumn>(FThreadTableColumns::NameColumnId);
	FTableColumn& Column = *ColumnRef;

	Column.SetIndex(ColumnIndex);

	Column.SetShortName(LOCTEXT("NameColumnName", "Name"));
	Column.SetTitleName(LOCTEXT("NameColumnTitle", "Thread Name"));
	Column.SetDescription(LOCTEXT("NameColumnDesc", "The name of the thread."));

	Column.SetFlags(ETableColumnFlags::CanBeHidden | ETableColumnFlags::CanBeFiltered);

	Column.SetHorizontalAlignment(HAlign_Left);
	Column.SetInitialWidth(200.0f);

	Column.SetDataType(ETableCellDataType::CString);

	TSharedRef<ITableCellValueGetter> Getter = MakeShared<FThreadColumnValueGetter<DefaultThreadFieldGetterFuncts::GetName>>();
	Column.SetValueGetter(Getter);

	TSharedRef<ITableCellValueFormatter> Formatter = MakeShared<FCStringValueFormatterAsText>();
	Column.SetValueFormatter(Formatter);

	TSharedRef<ITableCellValueSorter> Sorter = MakeShared<FSorterByCStringValue>(ColumnRef);
	Column.SetValueSorter(Sorter);

	Column.SetAggregation(ETableColumnAggregation::SameValue);

	AddColumn(ColumnRef);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Group Column

void FThreadTable::AddGroupColumn(int32 ColumnIndex)
{
	TSharedRef<FTableColumn> ColumnRef = MakeShared<FTableColumn>(FThreadTableColumns::GroupColumnId);
	FTableColumn& Column = *ColumnRef;

	Column.SetIndex(ColumnIndex);

	Column.SetShortName(LOCTEXT("GroupColumnName", "Group"));
	Column.SetTitleName(LOCTEXT("GroupColumnTitle", "Thread Group"));
	Column.SetDescription(LOCTEXT("GroupColumnDesc", "The group of the thread."));

	Column.SetFlags(ETableColumnFlags::ShouldBeVisible | ETableColumnFlags::CanBeHidden | ETableColumnFlags::CanBeFiltered);

	Column.SetHorizontalAlignment(HAlign_Left);
	Column.SetInitialWidth(120.0f);

	Column.SetDataType(ETableCellDataType::CString);

	TSharedRef<ITableCellValueGetter> Getter = MakeShared<FThreadColumnValueGetter<DefaultThreadFieldGetterFuncts::GetGroupName>>();
	Column.SetValueGetter(Getter);

	TSharedRef<ITableCellValueFormatter> Formatter = MakeShared<FCStringValueFormatterAsText>();
	Column.SetValueFormatter(Formatter);

	TSharedRef<ITableCellValueSorter> Sorter = MakeShared<FSorterByCStringValue>(ColumnRef);
	Column.SetValueSorter(Sorter);

	Column.SetAggregation(ETableColumnAggregation::SameValue);

	AddColumn(ColumnRef);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Priority Column
////////////////////////////////////////////////////////////////////////////////////////////////////

static FText ThreadPriorityToText(EThreadPriority InPriority)
{
	switch (InPriority)
	{
	case TPri_Normal:				return LOCTEXT("ThreadPriority_Normal", "Normal");
	case TPri_AboveNormal:			return LOCTEXT("ThreadPriority_AboveNormal", "Above Normal");
	case TPri_BelowNormal:			return LOCTEXT("ThreadPriority_BelowNormal", "Below Normal");
	case TPri_Highest:				return LOCTEXT("ThreadPriority_Highest", "Highest");
	case TPri_Lowest:				return LOCTEXT("ThreadPriority_Lowest", "Lowest");
	case TPri_SlightlyBelowNormal:	return LOCTEXT("ThreadPriority_SlightlyBelowNormal", "Slightly Below Normal");
	case TPri_TimeCritical:			return LOCTEXT("ThreadPriority_TimeCritical", "Time Critical");
	default:						return LOCTEXT("ThreadPriority_Unknown", "Unknown");
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

class FThreadPriorityValueFormatter : public FTableCellValueFormatter
{
public:
	virtual FText FormatValue(const TOptional<FTableCellValue>& InValue) const override
	{
		if (InValue.IsSet())
		{
			return ThreadPriorityToText((EThreadPriority)InValue.GetValue().Int64);
		}
		return FText::GetEmpty();
	}
	virtual FText FormatValueForTooltip(const TOptional<FTableCellValue>& InValue) const override
	{
		if (InValue.IsSet())
		{
			return FText::Format(LOCTEXT("ThreadPriorityTooltipFmt", "{0} ({1})"),
				ThreadPriorityToText((EThreadPriority)InValue.GetValue().Int64),
				FText::AsNumber(InValue.GetValue().Int64, &FNumberFormattingOptions::DefaultNoGrouping()));
		}
		return FText::GetEmpty();
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////

void FThreadTable::AddPriorityColumn(int32 ColumnIndex)
{
	TSharedRef<FTableColumn> ColumnRef = MakeShared<FTableColumn>(FThreadTableColumns::PriorityColumnId);
	FTableColumn& Column = *ColumnRef;

	Column.SetIndex(ColumnIndex);

	Column.SetShortName(LOCTEXT("PriorityColumnName", "Priority"));
	Column.SetTitleName(LOCTEXT("PriorityColumnTitle", "Thread Priority"));
	Column.SetDescription(LOCTEXT("PriorityColumnDesc", "The priority of the thread."));

	Column.SetFlags(ETableColumnFlags::ShouldBeVisible | ETableColumnFlags::CanBeHidden | ETableColumnFlags::CanBeFiltered);

	Column.SetHorizontalAlignment(HAlign_Left);
	Column.SetInitialWidth(100.0f);

	Column.SetDataType(ETableCellDataType::Int64);

	TSharedRef<ITableCellValueGetter> Getter = MakeShared<FThreadColumnValueGetter<DefaultThreadFieldGetterFuncts::GetPriority>>();
	Column.SetValueGetter(Getter);

	TSharedRef<ITableCellValueFormatter> Formatter = MakeShared<FThreadPriorityValueFormatter>();
	Column.SetValueFormatter(Formatter);

	class FSorterByThreadPriorityValue : public FBaseTableColumnSorter
	{
	public:
		FSorterByThreadPriorityValue(TSharedRef<FTableColumn> InColumnRef)
			: FBaseTableColumnSorter(InColumnRef)
		{
			ensure(InColumnRef->GetDataType() == ETableCellDataType::Int64);
		}

	private:
		int32 GetPrioritySortOrder(EThreadPriority ThreadPriority) const
		{
			switch (ThreadPriority)
			{
				case TPri_TimeCritical:			return 0;
				case TPri_Highest:				return 1;
				case TPri_AboveNormal:			return 2;
				case TPri_Normal:				return 3;
				case TPri_SlightlyBelowNormal:	return 4;
				case TPri_BelowNormal:			return 5;
				case TPri_Lowest:				return 6;
				default:						return int32(ThreadPriority);
			}
		}

// Default pre-sorting (group nodes sorts above leaf nodes)
#define INSIGHTS_DEFAULT_PRESORTING_NODES(A, B) \
{ \
	if (ShouldCancelSort()) \
	{ \
		return CancelSort(); \
	} \
	if (ShouldSortGroupsFirst() && A->IsGroup() != B->IsGroup()) \
	{ \
		return A->IsGroup(); \
	} \
}

// Default sorting
#define INSIGHTS_DEFAULT_SORTING_NODES(A, B) return A->GetDefaultSortOrder() < B->GetDefaultSortOrder();

	public:
		virtual void Sort(TArray<FBaseTreeNodePtr>& NodesToSort, ESortMode SortMode) const override
		{
			if (SortMode == ESortMode::Ascending)
			{
				NodesToSort.Sort([this](const FBaseTreeNodePtr& A, const FBaseTreeNodePtr& B) -> bool
				{
					INSIGHTS_DEFAULT_PRESORTING_NODES(A, B)

					const int32 AValue = A->Is<FThreadNode>() ? GetPrioritySortOrder(A->As<FThreadNode>().GetThreadPriority()) : INT_MAX;
					const int32 BValue = B->Is<FThreadNode>() ? GetPrioritySortOrder(B->As<FThreadNode>().GetThreadPriority()) : INT_MAX;

					if (AValue == BValue)
					{
						INSIGHTS_DEFAULT_SORTING_NODES(A, B)
					}
					else
					{
						// Sort by value (ascending).
						return AValue < BValue;
					}
				});
			}
			else // if (SortMode == ESortMode::Descending)
			{
				NodesToSort.Sort([this](const FBaseTreeNodePtr& A, const FBaseTreeNodePtr& B) -> bool
				{
					INSIGHTS_DEFAULT_PRESORTING_NODES(A, B)

					const int32 AValue = A->Is<FThreadNode>() ? GetPrioritySortOrder(A->As<FThreadNode>().GetThreadPriority()) : INT_MAX;
					const int32 BValue = B->Is<FThreadNode>() ? GetPrioritySortOrder(B->As<FThreadNode>().GetThreadPriority()) : INT_MAX;

					if (AValue == BValue)
					{
						INSIGHTS_DEFAULT_SORTING_NODES(A, B)
					}
					else
					{
						// Sort by value (descending).
						return BValue < AValue;
					}
				});
			}
		}

#undef INSIGHTS_DEFAULT_SORTING_NODES
#undef INSIGHTS_DEFAULT_PRESORTING_NODES
	};

	TSharedRef<ITableCellValueSorter> Sorter = MakeShared<FSorterByThreadPriorityValue>(ColumnRef);
	Column.SetValueSorter(Sorter);

	AddColumn(ColumnRef);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Track Visibility Column
////////////////////////////////////////////////////////////////////////////////////////////////////

class FThreadTrackVisibilityFormatter : public FTableCellValueFormatter
{
public:
	virtual FText FormatValue(const TOptional<FTableCellValue>& InValue) const override
	{
		return FText::GetEmpty();
	}

	virtual TSharedPtr<SWidget> GenerateCustomWidget(const FTableColumn& Column, const FBaseTreeNode& Node) const override
	{
		if (Node.IsGroup() || !Node.Is<FThreadNode>())
		{
			return nullptr;
		}

		const FThreadNode& ThreadNode = Node.As<FThreadNode>();

		// Only the thread id is captured (by value). The timing view and its shared state are
		// resolved inside each lambda, as they can be destroyed/recreated while this cell exists.
		const uint32 ThreadId = ThreadNode.GetThreadId();

		return SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(FMargin(2.0f, 0.0f, 2.0f, 0.0f))
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("TrackVisibilityCheckBoxTooltip", "Shows/hides the CPU timing track for this thread in the Timing view.\nCtrl + click will apply the new visibility to all selected threads (including threads in selected groups)."))
				.Visibility_Lambda([ThreadId]()
					{
						TSharedPtr<FThreadTimingSharedState> SharedState = GetThreadTimingSharedState();
						return (SharedState.IsValid() && SharedState->GetCpuTrack(ThreadId).IsValid()) ? EVisibility::Visible : EVisibility::Collapsed;
					})
				.IsChecked_Lambda([ThreadId]()
					{
						TSharedPtr<FThreadTimingSharedState> SharedState = GetThreadTimingSharedState();
						return (SharedState.IsValid() && SharedState->IsCpuTrackVisible(ThreadId)) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([ThreadId](ECheckBoxState NewState)
					{
						TSharedPtr<STimingView> TimingView = GetTimingView();
						TSharedPtr<FThreadTimingSharedState> SharedState = TimingView.IsValid() ? TimingView->GetThreadTimingSharedState() : nullptr;
						TSharedPtr<FCpuTimingTrack> Track = SharedState.IsValid() ? SharedState->GetCpuTrack(ThreadId) : nullptr;
						if (Track.IsValid())
						{
							Track->ToggleVisibility();
							TimingView->HandleTrackVisibilityChanged();

							if (FSlateApplication::Get().GetModifierKeys().IsControlDown())
							{
								// Apply same visibility to tracks of all selected nodes in the Threads panel.
								TSharedPtr<SThreadTableTreeView> ThreadsView = GetThreadsView();
								if (ThreadsView.IsValid())
								{
									const bool bVisibility = SharedState->IsCpuTrackVisible(ThreadId);
									ThreadsView->SetTracksVisibilityForSelection(bVisibility);
								}
							}
						}
					})
			];
	}

private:
	static TSharedPtr<STimingView> GetTimingView()
	{
		TSharedPtr<STimingProfilerWindow> Window = FTimingProfilerManager::Get()->GetProfilerWindow();
		return Window.IsValid() ? Window->GetTimingView() : nullptr;
	}

	static TSharedPtr<SThreadTableTreeView> GetThreadsView()
	{
		TSharedPtr<STimingProfilerWindow> Window = FTimingProfilerManager::Get()->GetProfilerWindow();
		return Window.IsValid() ? Window->GetThreadsView() : nullptr;
	}

	static TSharedPtr<FThreadTimingSharedState> GetThreadTimingSharedState()
	{
		TSharedPtr<STimingView> TimingView = GetTimingView();
		return TimingView.IsValid() ? TimingView->GetThreadTimingSharedState() : nullptr;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////

void FThreadTable::AddTrackVisibilityColumn(int32 ColumnIndex)
{
	TSharedRef<FTableColumn> ColumnRef = MakeShared<FTableColumn>(FThreadTableColumns::TrackVisibilityColumnId);
	FTableColumn& Column = *ColumnRef;

	Column.SetIndex(ColumnIndex);

	Column.SetShortName(LOCTEXT("TrackVisibilityColumnName", "Track"));
	Column.SetTitleName(LOCTEXT("TrackVisibilityColumnTitle", "Track Visibility"));
	Column.SetDescription(LOCTEXT("TrackVisibilityColumnDesc", "Shows/hides the CPU timing track for a thread in the Timing view.\nOnly available for threads that have a CPU timing track.\nCtrl + click a checkbox to apply the new visibility to all selected threads (including threads in selected groups)."));

	Column.SetFlags(ETableColumnFlags::ShouldBeVisible | ETableColumnFlags::CanBeHidden);

	Column.SetHorizontalAlignment(HAlign_Center);
	Column.SetInitialWidth(60.0f);

	// This column has no underlying cell value. The cell widget (a checkbox) reads/writes the
	// track visibility state directly from/to the timing view, on the game thread only.
	TSharedRef<ITableCellValueGetter> Getter = MakeShared<FTableCellValueGetter>();
	Column.SetValueGetter(Getter);

	TSharedRef<ITableCellValueFormatter> Formatter = MakeShared<FThreadTrackVisibilityFormatter>();
	Column.SetValueFormatter(Formatter);

	AddColumn(ColumnRef);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler

#undef LOCTEXT_NAMESPACE
