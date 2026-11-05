// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/BaseTreeNode.h"
#include "InsightsCore/Table/ViewModels/TableTreeNode.h"
#include "InsightsCore/Table/ViewModels/TreeNodeGrouping.h"
#include "InsightsCore/ViewModels/IBarGraphSegment.h"

namespace UE::Insights::ObjectProfiler
{

class FObjectNode;
class SObjectTableTreeView;

class FObjClassBarGraphSegment : public UE::Insights::IBarGraphSegment
{
	friend class FObjectGroupingByClass;

public:
	FObjClassBarGraphSegment() = default;
	virtual ~FObjClassBarGraphSegment() override = default;

	virtual double GetSize() const override { return Size; }
	virtual FText GetText() const override { return Text; }
	virtual FText GetToolTipText() const override { return ToolTipText; }
	virtual FLinearColor GetColor() const override { return Color; }
	virtual FLinearColor GetTextColor() const override { return TextColor; }
	virtual FLinearColor GetBorderColor() const override { return BorderColor; }

	/** Display names of the class category groups in this segment; the "Other" segment has several. */
	const TArray<FString>& GetCategories() const { return Categories; }

private:
	double Size = 0.0;
	FText Text;
	FText ToolTipText;
	FLinearColor Color = FLinearColor::White;
	FLinearColor TextColor = FLinearColor::Black;
	FLinearColor BorderColor = FLinearColor::Transparent;
	TArray<FString> Categories;
};

class FObjectGroupingByClass : public FTreeNodeGrouping
{
	INSIGHTS_DECLARE_RTTI(FObjectGroupingByClass, FTreeNodeGrouping)

public:
	FObjectGroupingByClass(TWeakPtr<SObjectTableTreeView> InTreeView);
	virtual ~FObjectGroupingByClass() override;

	virtual bool IsCategoryGrouping() const = 0;

	bool ShouldHideObjectBaseClass() const { return bShouldHideObjectBaseClass; }
	void SetShouldHideObjectBaseClass(bool bOnOff) { bShouldHideObjectBaseClass = bOnOff; }

	/** Whether this grouping updates the Estimated Memory Breakdown bar; it does so only when it produces the top-level breakdown (see GroupNodes). */
	bool ShouldTryUpdateSegmentedBarGraph() const { return bTryUpdateSegmentedBarGraph; }
	void SetShouldTryUpdateSegmentedBarGraph(bool bOnOff) { bTryUpdateSegmentedBarGraph = bOnOff; }

	/** Keeps only the class category groups with these display names (an empty array keeps all). Thread safe; the caller invalidates the grouping. */
	void SetCategoryFilter(TArray<FString> InCategoryFilter);
	TArray<FString> GetCategoryFilter() const;

	virtual void GroupNodes(const TArray<FTableTreeNodePtr>& Nodes, FTableTreeNode& ParentGroup, TWeakPtr<FTable> InParentTable, IAsyncOperationProgress& InAsyncOperationProgress) const override;

private:
	void UpdateSegmentedBarGraph(const FTableTreeNode& ParentGroup, const TArray<FString>& InCategoryFilter, uint32 InSnapshotId, IAsyncOperationProgress& InAsyncOperationProgress) const;
	void FilterCategoryGroups(FTableTreeNode& ParentGroup, TWeakPtr<FTable> InParentTable, const TArray<FString>& InCategoryFilter) const;

private:
	TWeakPtr<SObjectTableTreeView> WeakObjectTableTreeView;
	bool bShouldHideObjectBaseClass = true;
	bool bTryUpdateSegmentedBarGraph = true;

	mutable FCriticalSection CategoryFilterLock; // set on the game thread, read by GroupNodes on a task thread
	TArray<FString> CategoryFilter;
	FLinearColor FilteredSegmentColor; // resolved in the constructor; the theme colors are not read on the task thread
};

class FObjectGroupingByClassCategory : public FObjectGroupingByClass
{
	INSIGHTS_DECLARE_RTTI(FObjectGroupingByClassCategory, FObjectGroupingByClass)

public:
	FObjectGroupingByClassCategory(TWeakPtr<SObjectTableTreeView> InTreeView);
	virtual ~FObjectGroupingByClassCategory() override;

	virtual bool IsCategoryGrouping() const override { return true; }

private:
};

class FObjectGroupingByClassHierarchy : public FObjectGroupingByClass
{
	INSIGHTS_DECLARE_RTTI(FObjectGroupingByClassHierarchy, FObjectGroupingByClass)

public:
	FObjectGroupingByClassHierarchy(TWeakPtr<SObjectTableTreeView> InTreeView);
	virtual ~FObjectGroupingByClassHierarchy() override;

	virtual bool IsCategoryGrouping() const override { return false; }

private:
};

class FClassObjectGroupNode : public FCustomTableTreeNode
{
	friend class FObjectGroupingByClassCategory;

	INSIGHTS_DECLARE_RTTI(FClassObjectGroupNode, FCustomTableTreeNode)

public:
	FClassObjectGroupNode(TWeakPtr<FTable> InParentTable, const FText& InDisplayName, uint32 InClassId);
	virtual ~FClassObjectGroupNode() override;

	int64 GetSystemMemorySize() const { return SystemMemorySize; }
	int64 GetVideoMemorySize() const { return VideoMemorySize; }
	int64 GetEstimatedMemorySize() const { return SystemMemorySize + VideoMemorySize; }
	double GetEstimatedMemoryImpact() const { return Impact; }

	void UpdateEstimatedMemory(int64 TotalMemorySize, bool bUseTotalEstimatedMemory);

private:
	uint32 ClassId;
	int64 SystemMemorySize = 0;
	int64 VideoMemorySize = 0;
	double Impact = 0.0;
	bool bIsUpdated = false;
};

} // namespace UE::Insights::ObjectProfiler
