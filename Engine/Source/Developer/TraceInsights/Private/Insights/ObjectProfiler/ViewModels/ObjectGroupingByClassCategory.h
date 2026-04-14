// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/BaseTreeNode.h"
#include "InsightsCore/Table/ViewModels/TableTreeNode.h"
#include "InsightsCore/Table/ViewModels/TreeNodeGrouping.h"

namespace UE::Insights::ObjectProfiler
{

class FObjectNode;
class SObjectTableTreeView;
class FClassObjectGroupNode;

class FObjectGroupingByClassCategory : public FTreeNodeGrouping
{
	INSIGHTS_DECLARE_RTTI(FObjectGroupingByClassCategory, FTreeNodeGrouping)

public:
	FObjectGroupingByClassCategory(TWeakPtr<SObjectTableTreeView> InTreeView);
	virtual ~FObjectGroupingByClassCategory() override;

	virtual void GroupNodes(const TArray<FTableTreeNodePtr>& Nodes, FTableTreeNode& ParentGroup, TWeakPtr<FTable> InParentTable, IAsyncOperationProgress& InAsyncOperationProgress) const override;

private:
	void UpdateSegmentedBarGraph(FTableTreeNode& ParentGroup) const;

private:
	TWeakPtr<SObjectTableTreeView> WeakObjectTableTreeView;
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

	void UpdateEstimatedMemory(int64 TotalMemorySize);

private:
	uint32 ClassId;
	int64 SystemMemorySize = 0;
	int64 VideoMemorySize = 0;
	double Impact = 0.0;
	bool bIsUpdated = false;
};

} // namespace UE::Insights::ObjectProfiler
