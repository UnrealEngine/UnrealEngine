// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MemAllocGroupingBySize.h"

// TraceInsightsCore
#include "InsightsCore/Common/AsyncOperationProgress.h"

// TraceInsights
#include "Insights/MemoryProfiler/ViewModels/MemAllocNode.h"

#define LOCTEXT_NAMESPACE "UE::Insights::MemoryProfiler::FMemAllocNode"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemAllocGroupingBySize
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FMemAllocGroupingBySize)

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemAllocGroupingBySize::FMemAllocGroupingBySize()
	: FTreeNodeGrouping(
		LOCTEXT("Grouping_BySize_ShortName", "Size"),
		LOCTEXT("Grouping_BySize_TitleName", "By Size"),
		LOCTEXT("Grouping_BySize_Desc", "Group allocations based on their size."),
		nullptr)
{
	ResetThresholdsPow2();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemAllocGroupingBySize::~FMemAllocGroupingBySize()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemAllocGroupingBySize::ResetThresholdsPow2()
{
	bIsPow2 = true;

	Thresholds.Reset(65);

	Thresholds.Add({ 0, LOCTEXT("Grouping_BySize_0", "00 : 0 bytes") });
	Thresholds.Add({ 1, LOCTEXT("Grouping_BySize_1", "01 : 1 byte") });
	Thresholds.Add({ 3, LOCTEXT("Grouping_BySize_2", "02 : 2 or 3 bytes") });

	FNumberFormattingOptions FormattingOptions;
	FormattingOptions.MinimumIntegralDigits = 2;

	FNumberFormattingOptions FormattingOptionsMem;
	FormattingOptionsMem.MaximumFractionalDigits = 1;

	for (uint32 Index = 3; Index < 64; ++Index)
	{
		const uint64 Size1 = 1ULL << (Index - 1);
		const uint64 Size2 = 1ULL << Index;
		const FText Name = FText::Format(LOCTEXT("Grouping_BySize_Pow2_Fmt", "{0} : [{1} .. {2})"),
			FText::AsNumber(Index, &FormattingOptions),
			FText::AsMemory(Size1, &FormattingOptionsMem),
			FText::AsMemory(Size2, &FormattingOptionsMem));
		Thresholds.Add({ Size2 - 1ULL, Name });
	}

	const FText Name64 = FText::Format(LOCTEXT("Grouping_BySize_64_Fmt", "64 : [{0} .. MAX]"), FText::AsMemory(1ULL << 63, &FormattingOptionsMem));
	Thresholds.Add({ ~0ULL, Name64 });
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemAllocGroupingBySize::GroupNodes(
	const TArray<FTableTreeNodePtr>& Nodes,
	FTableTreeNode& ParentGroup,
	TWeakPtr<FTable> InParentTable,
	IAsyncOperationProgress& InAsyncOperationProgress) const
{
	check(Thresholds.Num() > 0);

	TArray<FTableTreeNodePtr> GroupMap; // Node for each ThresholdIndex
	GroupMap.AddDefaulted(Thresholds.Num());

	ParentGroup.ClearChildren();

	FTableTreeNodePtr UnsetGroupPtr = nullptr;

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

		FTableTreeNodePtr GroupPtr = nullptr;

		const FMemAllocNode& MemAllocNode = static_cast<const FMemAllocNode&>(*NodePtr);
		const FMemoryAlloc* Alloc = MemAllocNode.GetMemAlloc();
		if (Alloc)
		{
			const uint64 Size = FMath::Abs(Alloc->GetSize());

			uint32 ThresholdIndex;
			if (bIsPow2)
			{
				ThresholdIndex = 64u - static_cast<uint32>(FMath::CountLeadingZeros64(Size));
			}
			else
			{
				ThresholdIndex = uint32(Algo::UpperBoundBy(Thresholds, Size, &FThreshold::Size));
				if (ensure(ThresholdIndex > 0))
				{
					--ThresholdIndex;
				}
			}
			check(ThresholdIndex < uint32(Thresholds.Num()));

			GroupPtr = GroupMap[ThresholdIndex];
			if (!GroupPtr)
			{
				const FThreshold& Threshold = Thresholds[ThresholdIndex];
				GroupPtr = MakeShared<FCustomTableTreeNode>(InParentTable, Threshold.Name);
				GroupPtr->SetExpansion(false);
				ParentGroup.AddChildAndSetParent(GroupPtr);
				GroupMap[ThresholdIndex] = GroupPtr;
			}
		}

		if (GroupPtr != nullptr)
		{
			GroupPtr->AddChildAndSetParent(NodePtr);
		}
		else
		{
			if (!UnsetGroupPtr)
			{
				UnsetGroupPtr = MakeShared<FCustomTableTreeNode>(InParentTable, LOCTEXT("GroupName_NA", "N/A"));
				UnsetGroupPtr->SetExpansion(false);
				ParentGroup.AddChildAndSetParent(UnsetGroupPtr);
			}
			UnsetGroupPtr->AddChildAndSetParent(NodePtr);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler

#undef LOCTEXT_NAMESPACE
