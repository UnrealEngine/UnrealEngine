// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// TraceServices
#include "TraceServices/Model/Memory.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TableTreeNode.h"
#include "InsightsCore/Table/ViewModels/TreeNodeGrouping.h"

// TraceInsights
#include "Insights/MemoryProfiler/ViewModels/MemorySharedState.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTag.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTracker.h"
#include "Insights/MemoryProfiler/ViewModels/MemTagTable.h"

namespace TraceServices
{
	struct FMemoryProfilerAggregatedStats
	{
		uint32 Type;
		uint32 InstanceCount = 0U;
		uint64 Min = 0U;
		uint64 Max = 0U;
		uint64 Average = 0U;
		//uint64 Median = 0U;
	};
}

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FMemTagStats
{
	int64 SizeA = 0; // memory size, in [bytes], for current LLM tag, at time marker A
	int64 SizeB = 0; // memory size, in [bytes], for current LLM tag, at time marker B
	int64 SizeBudget = 0;
	int64 SampleCount = 0;
	int64 SizeMin = 0;
	int64 SizeMax = 0;
	int64 SizeAverage = 0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagNode;

/** Type definition for shared pointers to instances of FMemTagNode. */
typedef TSharedPtr<class FMemTagNode> FMemTagNodePtr;

/** Type definition for shared references to instances of FMemTagNode. */
typedef TSharedRef<class FMemTagNode> FMemTagNodeRef;

/** Type definition for shared references to const instances of FMemTagNode. */
typedef TSharedRef<const class FMemTagNode> FMemTagNodeRefConst;

/** Type definition for weak references to instances of FMemTagNode. */
typedef TWeakPtr<class FMemTagNode> FMemTagNodeWeak;

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * Class used to store information about an LLM tag node (used in the SMemTagTreeView).
 */
class FMemTagNode : public FTableTreeNode
{
	INSIGHTS_DECLARE_RTTI(FMemTagNode, FTableTreeNode)

public:
	/** Initialization constructor for the MemTag node. */
	explicit FMemTagNode(TWeakPtr<FMemTagTable> InParentTable, FMemoryTag& InMemTag)
		: FTableTreeNode(FName("tag", InMemTag.GetIndex() + 1), InParentTable, InMemTag.GetIndex())
		, MemTag(&InMemTag)
	{
	}

	/** Initialization constructor for the group node. */
	explicit FMemTagNode(TWeakPtr<FMemTagTable> InParentTable, const FName InGroupName)
		: FTableTreeNode(InGroupName, InParentTable)
		, MemTag(nullptr)
	{
	}

	bool IsValidMemTag() const { return MemTag != nullptr; }
	FMemoryTag* GetMemTag() const { return MemTag; }

	FMemoryTagId GetMemTagId() const { return MemTag ? MemTag->GetId() : FMemoryTag::InvalidTagId; }
	FText GetTagText() const;
	const TCHAR* GetTagName() const;

	FMemoryTrackerId GetMemTrackerId() const { return MemTag ? MemTag->GetTrackerId() : FMemoryTracker::InvalidTrackerId; }
	FText GetTrackerText() const;
	const TCHAR* GetTrackerName() const;

	FMemoryTagSetId GetMemTagSetId() const { return MemTag ? MemTag->GetTagSetId() : FMemoryTagSet::InvalidTagSetId; }
	FText GetTagSetText() const;
	const TCHAR* GetTagSetName() const;

	virtual const FText GetDisplayName() const override;
	virtual const FText GetExtraDisplayName() const override;
	virtual bool HasExtraDisplayName() const override;
	virtual const FText GetTooltipText() const override;

	bool IsAddedToGraph() const { return MemTag && MemTag->IsAddedToGraph(); }

	virtual const FSlateBrush* GetIcon() const override;
	virtual FLinearColor GetIconColor() const override;
	virtual FLinearColor GetColor() const override;

	FMemTagNodePtr GetParentTagNode() const { return ParentTagNode; }
	FMemoryTag* GetParentMemTag() const { return ParentTagNode.IsValid() ? ParentTagNode->GetMemTag() : nullptr; }
	void SetParentTagNode(FMemTagNodePtr NodePtr) { ParentTagNode = NodePtr; }

	const FMemTagStats& GetStats() const { return Stats; }
	FMemTagStats& GetStats() { return Stats; }

	int64 GetSizeA() const { return Stats.SizeA; }
	int64 GetSizeB() const { return Stats.SizeB; }
	int64 GetSizeDiff() const { return Stats.SizeB - Stats.SizeA; }
	int64 GetSizeBudget() const { return Stats.SizeBudget; }
	int64 GetSampleCount() const { return Stats.SampleCount; }
	int64 GetSizeMin() const { return Stats.SizeMin; }
	int64 GetSizeMax() const { return Stats.SizeMax; }
	int64 GetSizeAverage() const { return Stats.SizeAverage; }

	bool HasSizeBudget() const { return Stats.SizeBudget != 0; }
	void ResetSizeBudget() { Stats.SizeBudget = 0; }
	void SetSizeBudget(int64 InSizeBudget) { Stats.SizeBudget = InSizeBudget; }
	void ResetAggregatedStats();

private:
	FMemoryTag* MemTag;
	FMemTagNodePtr ParentTagNode = nullptr;
	FMemTagStats Stats;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
