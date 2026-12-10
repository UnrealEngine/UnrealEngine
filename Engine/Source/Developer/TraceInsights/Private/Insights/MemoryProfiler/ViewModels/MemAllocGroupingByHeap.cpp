// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MemAllocGroupingByHeap.h"

#include "Internationalization/Internationalization.h"

// TraceServices
#include "Common/ProviderLock.h"

// TraceInsightsCore
#include "InsightsCore/Common/AsyncOperationProgress.h"

// TraceInsights
#include "Insights/MemoryProfiler/ViewModels/MemAllocNode.h"

#define LOCTEXT_NAMESPACE "UE::Insights::MemoryProfiler::FMemAllocNode"

namespace UE::Insights::MemoryProfiler
{

INSIGHTS_IMPLEMENT_RTTI(FMemAllocGroupingByHeap)

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemAllocGroupingByHeap::FMemAllocGroupingByHeap(const TraceServices::IAllocationsProvider& InAllocProvider)
	: FTreeNodeGrouping(
		LOCTEXT("Grouping_ByHeap_ShortName", "Heap"),
		LOCTEXT("Grouping_ByHeap_TitleName", "By Heap"),
		LOCTEXT("Grouping_ByHeap_Desc", "Creates a tree based on heap."),
		nullptr)
	, AllocProvider(InAllocProvider)
{
	SetColor(FLinearColor(1.0f, 0.45f, 0.6f, 1.0f));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemAllocGroupingByHeap::~FMemAllocGroupingByHeap()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemHeapTreeNode : public FTableTreeNode
{
	INSIGHTS_DECLARE_RTTI(FMemHeapTreeNode, FTableTreeNode)

public:
	/** Initialization constructor for the group node. */
	explicit FMemHeapTreeNode(TWeakPtr<FTable> InParentTable, const FText& InDisplayName)
		: FTableTreeNode(InParentTable)
		, DisplayName(InDisplayName)
	{
	}

	virtual ~FMemHeapTreeNode()
	{
	}

	virtual const FText GetDisplayName() const override final
	{
		return DisplayName;
	}

	virtual FLinearColor GetIconColor() const override final
	{
		return FLinearColor(1.0f, 0.45f, 0.6f, 1.0f);
	}

	virtual FLinearColor GetColor() const override final
	{
		return FLinearColor(1.0f, 0.45f, 0.6f, 1.0f);
	}

private:
	FText DisplayName;
};

INSIGHTS_IMPLEMENT_RTTI(FMemHeapTreeNode)

////////////////////////////////////////////////////////////////////////////////////////////////////

static FTableTreeNodePtr MakeGroupNodeHierarchy(const TraceServices::IAllocationsProvider::FHeapSpec& InHeap, TWeakPtr<FTable>& InParentTable, TArray<FTableTreeNodePtr>& NodeTable)
{
	const int32 HeapIndex = int32(InHeap.Id);
	check(HeapIndex >= 0);

	if (HeapIndex >= NodeTable.Num())
	{
		NodeTable.AddDefaulted(HeapIndex - NodeTable.Num() + 1);
	}

	auto HeapGroup = MakeShared<FMemHeapTreeNode>(InParentTable, FText::FromString(InHeap.Name));

	FTableTreeNodePtr HeapsSubGroup;
	if (uint32(InHeap.Flags) & uint32(EMemoryTraceHeapFlags::Root))
	{
		HeapsSubGroup = MakeShared<FCustomTableTreeNode>(InParentTable, LOCTEXT("GroupName_Heaps", "Heaps"));
		HeapGroup->AddChildAndSetParent(HeapsSubGroup);

		auto AllocsSubGroup = MakeShared<FCustomTableTreeNode>(InParentTable, LOCTEXT("GroupName_Allocs", "Allocs"));
		HeapGroup->AddChildAndSetParent(AllocsSubGroup);

		NodeTable[HeapIndex] = AllocsSubGroup;
	}
	else
	{
		HeapsSubGroup = HeapGroup;
		NodeTable[HeapIndex] = HeapGroup;
	}

	for (TraceServices::IAllocationsProvider::FHeapSpec* ChildSpec : InHeap.Children)
	{
		auto ChildNode = MakeGroupNodeHierarchy(*ChildSpec, InParentTable, NodeTable);
		HeapsSubGroup->AddChildAndSetParent(ChildNode);
	}

	return HeapGroup;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemAllocGroupingByHeap::GroupNodes(
	const TArray<FTableTreeNodePtr>& Nodes,
	FTableTreeNode& ParentGroup,
	TWeakPtr<FTable> InParentTable,
	IAsyncOperationProgress& InAsyncOperationProgress) const
{
	ParentGroup.ClearChildren();

	// Build heap hierarchy
	TArray<FTableTreeNodePtr> HeapNodes;

	{
		TraceServices::FProviderReadScopeLock _(AllocProvider);
		AllocProvider.EnumerateRootHeaps(
			[&](HeapId Id, const TraceServices::IAllocationsProvider::FHeapSpec& Spec)
			{
				FTableTreeNodePtr RootHeapGroup = MakeGroupNodeHierarchy(Spec, InParentTable, HeapNodes);
				ParentGroup.AddChildAndSetParent(RootHeapGroup);
			});
	}

	// Add allocations nodes to heaps
	for (FTableTreeNodePtr NodePtr : Nodes)
	{
		if (InAsyncOperationProgress.ShouldCancelAsyncOp())
		{
			return;
		}

		if (NodePtr->IsGroup())
		{
			ParentGroup.AddChildAndSetParent(NodePtr);
			continue;
		}

		const FMemAllocNode& MemAllocNode = NodePtr->As<FMemAllocNode>();
		const FMemoryAlloc* Alloc = MemAllocNode.GetMemAlloc();

		if (Alloc)
		{
			//TODO: Calculating the real HeapId when the allocation is first added to the provider was too expensive, so deferring that operation to here could make sense.
			//const HeapId Heap = AllocProvider.GetParentBlock(Alloc->GetAddress());
			const HeapId RootHeapId = Alloc->GetRootHeap(); // for now, just use the root heap
			if (ensure(RootHeapId < uint32(HeapNodes.Num())))
			{
				FTableTreeNodePtr GroupPtr = HeapNodes[RootHeapId];
				if (ensure(GroupPtr.IsValid()))
				{
					constexpr uint32 MaxRootHeaps = 16; // see TraceServices\Private\Model\AllocationsProvider.h
					if (Alloc->IsHeap() && RootHeapId < MaxRootHeaps)
					{
						check(GroupPtr->GetParent().IsValid());
						check(GroupPtr->GetParent()->GetChildrenCount() > 0);
						GroupPtr->GetParent()->GetChildren()[0]->AddChildAndSetParent(NodePtr);
					}
					else
					{
						GroupPtr->AddChildAndSetParent(NodePtr);
					}
				}
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler

#undef LOCTEXT_NAMESPACE
