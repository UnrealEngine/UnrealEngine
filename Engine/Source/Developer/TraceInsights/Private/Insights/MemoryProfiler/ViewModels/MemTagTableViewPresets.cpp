// Copyright Epic Games, Inc. All Rights Reserved.

#include "MemTagTableViewPresets.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TreeNodeGrouping.h"
#include "InsightsCore/Table/Widgets/STableTreeView.h"

// TraceInsights
#include "Insights/MemoryProfiler/ViewModels/MemTagTable.h"
#include "Insights/MemoryProfiler/Widgets/SMemTagTreeView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::MemoryProfiler::SMemTagTableTreeView"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// Default View

TSharedRef<ITableTreeViewPreset> FMemTagTableViewPresets::CreateDefaultViewPreset(SMemTagTreeView& TableTreeView)
{
	class FDefaultViewPreset : public ITableTreeViewPreset
	{
	public:
		virtual FText GetName() const override
		{
			return LOCTEXT("Default_PresetName", "Default");
		}
		virtual FText GetToolTip() const override
		{
			return LOCTEXT("Default_PresetToolTip", "Default View\nConfigure the tree view to show the default LLM tags info.");
		}
		virtual FName GetSortColumn() const override
		{
			return FMemTagTableColumns::TagNameColumnId;
		}
		virtual EColumnSortMode::Type GetSortMode() const override
		{
			return EColumnSortMode::Type::Ascending;
		}
		virtual void SetCurrentGroupings(const TArray<TSharedPtr<FTreeNodeGrouping>>& InAvailableGroupings, TArray<TSharedPtr<FTreeNodeGrouping>>& InOutCurrentGroupings) const override
		{
			InOutCurrentGroupings.Reset();

			check(InAvailableGroupings[0]->Is<FTreeNodeGroupingFlat>());
			InOutCurrentGroupings.Add(InAvailableGroupings[0]);
		}
		virtual void GetColumnConfigSet(TArray<FTableColumnConfig>& InOutConfigSet) const override
		{
			InOutConfigSet.Add({ FTable::GetHierarchyColumnId(),          true, 120.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::TagNameColumnId,    true, 400.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeAColumnId,      true, 100.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeBudgetColumnId, true, 100.0f });
		}
	};
	return MakeShared<FDefaultViewPreset>();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Difference View

TSharedRef<ITableTreeViewPreset> FMemTagTableViewPresets::CreateDiffViewPreset(SMemTagTreeView& TableTreeView)
{
	class FDiffViewPreset : public ITableTreeViewPreset
	{
	public:
		virtual FText GetName() const override
		{
			return LOCTEXT("Diff_PresetName", "Diff B-A");
		}
		virtual FText GetToolTip() const override
		{
			return LOCTEXT("Diff_PresetToolTip", "Difference View\nConfigure the tree view to investigate variation of LLM tags between two snapshots.");
		}
		virtual FName GetSortColumn() const override
		{
			return FMemTagTableColumns::TagNameColumnId;
		}
		virtual EColumnSortMode::Type GetSortMode() const override
		{
			return EColumnSortMode::Type::Ascending;
		}
		virtual void SetCurrentGroupings(const TArray<TSharedPtr<FTreeNodeGrouping>>& InAvailableGroupings, TArray<TSharedPtr<FTreeNodeGrouping>>& InOutCurrentGroupings) const override
		{
			InOutCurrentGroupings.Reset();

			check(InAvailableGroupings[0]->Is<FTreeNodeGroupingFlat>());
			InOutCurrentGroupings.Add(InAvailableGroupings[0]);
		}
		virtual void GetColumnConfigSet(TArray<FTableColumnConfig>& InOutConfigSet) const override
		{
			InOutConfigSet.Add({ FTable::GetHierarchyColumnId(),          true, 120.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::TagNameColumnId,    true, 400.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeAColumnId,      true, 80.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeBColumnId,      true, 80.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeDiffColumnId,   true, 80.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeBudgetColumnId, true, 80.0f });
		}
	};
	return MakeShared<FDiffViewPreset>();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Min-Max View

TSharedRef<ITableTreeViewPreset> FMemTagTableViewPresets::CreateMinMaxViewPreset(SMemTagTreeView& TableTreeView)
{
	class FMinMaxViewPreset : public ITableTreeViewPreset
	{
	public:
		virtual FText GetName() const override
		{
			return LOCTEXT("MinMax_PresetName", "Min-Max");
		}
		virtual FText GetToolTip() const override
		{
			return LOCTEXT("MinMax_PresetToolTip", "Min-Max View\nConfigure the tree view to investigate the aggregated LLM stats for the selected time region.");
		}
		virtual FName GetSortColumn() const override
		{
			return FMemTagTableColumns::TagNameColumnId;
		}
		virtual EColumnSortMode::Type GetSortMode() const override
		{
			return EColumnSortMode::Type::Ascending;
		}
		virtual void SetCurrentGroupings(const TArray<TSharedPtr<FTreeNodeGrouping>>& InAvailableGroupings, TArray<TSharedPtr<FTreeNodeGrouping>>& InOutCurrentGroupings) const override
		{
			InOutCurrentGroupings.Reset();

			check(InAvailableGroupings[0]->Is<FTreeNodeGroupingFlat>());
			InOutCurrentGroupings.Add(InAvailableGroupings[0]);
		}
		virtual void GetColumnConfigSet(TArray<FTableColumnConfig>& InOutConfigSet) const override
		{
			InOutConfigSet.Add({ FTable::GetHierarchyColumnId(),           true, 120.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::TagNameColumnId,     true, 400.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeMinColumnId,     true, 80.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeMaxColumnId,     true, 80.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeAverageColumnId, true, 80.0f });
			InOutConfigSet.Add({ FMemTagTableColumns::SizeBudgetColumnId,  true, 80.0f });
		}
	};
	return MakeShared<FMinMaxViewPreset>();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler

#undef LOCTEXT_NAMESPACE
