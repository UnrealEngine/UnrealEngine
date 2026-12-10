// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MemAllocGroupingBySwapPage.h"

#include "Internationalization/Internationalization.h"

// TraceServices
#include "Common/ProviderLock.h"

// TraceInsights
#include "Insights/MemoryProfiler/ViewModels/MemAllocNode.h"
#include "Insights/MemoryProfiler/ViewModels/MemAllocValueNode.h"

#define LOCTEXT_NAMESPACE "UE::Insights::MemoryProfiler::FMemAllocNode"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemSwapPageTreeNode
////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemSwapPageTreeNode : public FTableTreeNode
{
	INSIGHTS_DECLARE_RTTI(FMemSwapPageTreeNode, FTableTreeNode)

public:
	/** Initialization constructor for the group node. */
	explicit FMemSwapPageTreeNode(TWeakPtr<FTable> InParentTable, const FText& InDisplayName)
		: FTableTreeNode(InParentTable)
		, DisplayName(InDisplayName)
	{
	}

	virtual ~FMemSwapPageTreeNode()
	{
	}

	virtual const FText GetDisplayName() const override final
	{
		return DisplayName;
	}

	virtual FLinearColor GetIconColor() const override final
	{
		return FLinearColor(0.3f, 0.8f, 0.4f, 1.0f);
	}

	virtual FLinearColor GetColor() const override final
	{
		return FLinearColor(0.2f, 0.8f, 0.4f, 1.0f);
	}

private:
	FText DisplayName;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FMemSwapPageTreeNode)

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemSwappedAllocsTreeNode
////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemSwappedAllocsTreeNode : public FMemAllocValueNode
{
	INSIGHTS_DECLARE_RTTI(FMemSwappedAllocsTreeNode, FMemAllocValueNode)

public:
	/** Initialization constructor for the group node. */
	explicit FMemSwappedAllocsTreeNode(TWeakPtr<FTable> InParentTable, const FText& InDisplayName, int64 InSwappedSize)
		: FMemAllocValueNode(InParentTable)
		, DisplayName(InDisplayName)
		, SwappedSize(InSwappedSize)
	{
	}

	virtual ~FMemSwappedAllocsTreeNode()
	{
	}

	virtual const FText GetDisplayName() const override final
	{
		return DisplayName;
	}

	virtual FLinearColor GetIconColor() const override final
	{
		return FLinearColor(0.3f, 0.8f, 0.4f, 1.0f);
	}

	virtual FLinearColor GetColor() const override final
	{
		return FLinearColor(0.4f, 0.5f, 0.4f, 1.0f);
	}

	virtual int64 GetValueI64() const override final
	{
		return SwappedSize;
	}

private:
	FText DisplayName;
	int64 SwappedSize;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FMemSwappedAllocsTreeNode)

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemAllocGroupingBySwapPage
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FMemAllocGroupingBySwapPage)

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemAllocGroupingBySwapPage::FMemAllocGroupingBySwapPage(const TraceServices::IAllocationsProvider& InAllocProvider, bool bInIsInverted, bool bInIsGroupingByFunction)
	: FMemAllocGroupingByCallstack(
		bInIsInverted ? LOCTEXT("Grouping_BySwapCallstack2_ShortName", "In-Swap Inverted Alloc Callstack")
					  : LOCTEXT("Grouping_BySwapCallstack1_ShortName", "In-Swap Alloc Callstack"),
		bInIsInverted ? LOCTEXT("Grouping_BySwapCallstack2_TitleName", "By In-Swap Inverted Alloc Callstack")
					  : LOCTEXT("Grouping_BySwapCallstack1_TitleName", "By In-Swap Alloc Callstack"),
		LOCTEXT("Grouping_SwapCallstack_Desc", "Creates a tree based on callstack of each allocation which is in swap memory."),
		nullptr,
		true /*bInIsAllocCallstack*/,
		bInIsInverted,
		bInIsGroupingByFunction)
	, AllocProvider(InAllocProvider)
{
	SetColor(FLinearColor(0.2f, 0.8f, 0.4f, 1.0f));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemAllocGroupingBySwapPage::~FMemAllocGroupingBySwapPage()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemAllocGroupingBySwapPage::GroupNodes(
	const TArray<FTableTreeNodePtr>& Nodes,
	FTableTreeNode& ParentGroup,
	TWeakPtr<FTable> InParentTable,
	IAsyncOperationProgress& InAsyncOperationProgress) const
{
	ParentGroup.ClearChildren();

	FSwapNodeMap SwapNodes;
	GatherSwapNodes(Nodes, SwapNodes, InParentTable, InAsyncOperationProgress);

	GroupNodesInternal(Nodes, ParentGroup, InParentTable, InAsyncOperationProgress,
		[this, InParentTable, &SwapNodes]
		(FTableTreeNodePtr& InTableTreeNodePtr)
		{
			return ProcessNodeForSwapInfo(InTableTreeNodePtr, InParentTable, SwapNodes);
		});
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemAllocGroupingBySwapPage::GatherSwapNodes(const TArray<FTableTreeNodePtr>& Nodes, FSwapNodeMap& SwapNodeMap, TWeakPtr<FTable> InParentTable, IAsyncOperationProgress& InAsyncOperationProgress) const
{
	for (FTableTreeNodePtr NodePtr : Nodes)
	{
		if (InAsyncOperationProgress.ShouldCancelAsyncOp())
		{
			return;
		}

		if (!NodePtr->Is<FMemAllocNode>())
		{
			continue;
		}
		const FMemAllocNode& MemAllocNode = NodePtr->As<FMemAllocNode>();
		const FMemoryAlloc* Alloc = MemAllocNode.GetMemAlloc();

		if (Alloc && Alloc->IsSwap())
		{
			const FText DisplayName = FText::FromString(FString::Printf(TEXT("0x%016llx"), Alloc->GetAddress()));
			auto SwapEntry = MakeShared<FMemSwapPageTreeNode>(InParentTable, DisplayName);
			NodePtr->SetExpansion(false);
			SwapEntry->AddChildAndSetParent(NodePtr);

			ensure(SwapNodeMap.Find(Alloc->GetAddress()) == nullptr);
			SwapNodeMap.Add(Alloc->GetAddress(), SwapEntry);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FTableTreeNodePtr FMemAllocGroupingBySwapPage::ProcessNodeForSwapInfo(FTableTreeNodePtr& NodePtr, TWeakPtr<FTable> InParentTable, const FSwapNodeMap& SwapNodeMap) const
{
	if (!NodePtr->Is<FMemAllocNode>())
	{
		return FTableTreeNodePtr();
	}

	const FMemAllocNode& MemAllocNode = NodePtr->As<FMemAllocNode>();
	const FMemoryAlloc* Alloc = MemAllocNode.GetMemAlloc();

	const bool bIsInSwap = Alloc && Alloc->IsSwap();
	if (bIsInSwap || !Alloc)
	{
		return FTableTreeNodePtr(); // Remove the swap_xxx entries, they are added back underneath their respective alloc_xxxs
	}

	int64 SwappedSize = 0;

	const uint64 PageSize = AllocProvider.GetPlatformPageSize();
	const uint64 PageMask = ~(PageSize - 1);

	const uint64 AllocStart = Alloc->GetAddress();
	const uint64 AllocEnd = AllocStart + FMath::Max(Alloc->GetSize(), 1); // fake alloc to have at least 1 byte size to make page walking logic work
	const uint64 PageRangeStart = AllocStart & PageMask;
	const uint64 PageRangeEnd = (AllocEnd + PageSize - 1) & PageMask;

	TArray<FMemSwapPageTreeNodePtr> SwapPagesEncountered;

	// go through every memory page and check if the alloc is in swap, and record each page.
	for (uint64 PageAddress = PageRangeStart; PageAddress < PageRangeEnd; PageAddress += PageSize)
	{
		const FMemSwapPageTreeNodePtr* SwapNodePtrPtr = SwapNodeMap.Find(PageAddress);
		if (!SwapNodePtrPtr)
		{
			continue;
		}

		int64 AllocSizeInPage = int64(PageSize);

		if (PageAddress < AllocStart)
		{
			// adjust size if allocation starts after page start
			AllocSizeInPage -= int64(AllocStart - PageAddress);
			ensure(AllocSizeInPage >= 0);
		}
		if (PageAddress + PageSize > AllocEnd)
		{
			// adjust size if allocation ends before page end
			AllocSizeInPage -= int64(PageAddress + PageSize - AllocEnd);
			ensure(AllocSizeInPage >= 0);
		}

		if (AllocSizeInPage > 0)
		{
			SwapPagesEncountered.Add(*SwapNodePtrPtr);
			SwappedSize += AllocSizeInPage;
		}
	}

	if (SwapPagesEncountered.IsEmpty())
	{
		// remove allocs that are not in swap.
		return FTableTreeNodePtr();
	}

	check(SwappedSize > 0);

	// Wrap the alloc to provide Swap Size column info.
	ensure(SwappedSize <= FMath::Max(Alloc->GetSize(), 1));
	const FText SwappedDisplayName = FText::Format(LOCTEXT("SwapInfoNodeNameFmt", "{0} swap info"), NodePtr->GetDisplayName());
	auto SwappedWrapper = MakeShared<FMemSwappedAllocsTreeNode>(InParentTable, SwappedDisplayName, SwappedSize);
	SwappedWrapper->AddChildAndSetParent(NodePtr);

	auto SwapEventsGroup = MakeShared<FMemSwapPageTreeNode>(InParentTable, LOCTEXT("GroupName_SwapEvents", "Swap Events"));
	SwappedWrapper->AddChildAndSetParent(SwapEventsGroup);

	TWeakPtr<FMemAllocTable> MemAllocTable = StaticCastWeakPtr<FMemAllocTable>(InParentTable);
	if (MemAllocTable.IsValid())
	{
		// for each alloc we create a swap group that contains all of the swap events.
		for (FMemSwapPageTreeNodePtr& SwapPage : SwapPagesEncountered)
		{
			SwapPage->EnumerateChildren(
				[&SwapEventsGroup, &MemAllocTable]
				(const FBaseTreeNodePtr& ChildNode) -> bool
				{
					// duplicate swap alloc nodes
					if (ChildNode->Is<FMemAllocNode>())
					{
						const FMemAllocNode& SwapAllocNode = ChildNode->As<FMemAllocNode>();
						FMemAllocNodePtr DupeSwapNodePtr = MakeShared<FMemAllocNode>(MemAllocTable, SwapAllocNode.GetRowIndex());
						SwapEventsGroup->AddChildAndSetParent(DupeSwapNodePtr);
					}
					return true;
				});
		}
	}

	NodePtr = SwappedWrapper;

	return NodePtr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler

#undef LOCTEXT_NAMESPACE
