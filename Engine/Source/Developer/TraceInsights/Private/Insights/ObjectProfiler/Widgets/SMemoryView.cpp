// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMemoryView.h"

#include "Widgets/Layout/SSplitter.h"

// TraceInsightsCore
#include "InsightsCore/Widgets/SSegmentedBarGraph.h"

// TraceInsights
#include "Insights/ObjectProfiler/Widgets/SObjectDetailsView.h"
#include "Insights/ObjectProfiler/Widgets/SObjectTableTreeView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::SMemoryView"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

SMemoryView::SMemoryView()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SMemoryView::~SMemoryView()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemoryView::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.Padding(FMargin(4.0f, 4.0f, 4.0f, 0.0f))
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("SegmentedBarGraphTitle", "Estimated Memory Breakdown"))
		]

		+ SVerticalBox::Slot()
		.Padding(FMargin(4.0f, 2.0f, 4.0f, 4.0f))
		.AutoHeight()
		[
			SNew(SBox)
			.HeightOverride(22.0f)
			[
				SAssignNew(SegmentedBarGraph, SSegmentedBarGraph)
			]
		]

		+ SVerticalBox::Slot()
		[
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)

			+ SSplitter::Slot()
			.Value(0.6f)
			[
				SAssignNew(ObjectTableTreeView, SObjectTableTreeView)
			]

			+ SSplitter::Slot()
			.Value(0.4f)
			[
				SAssignNew(ObjectDetailsView, SObjectDetailsView)
			]
		]
	];

	ObjectTableTreeView->SetObjectDetailsView(ObjectDetailsView.ToWeakPtr());
	ObjectTableTreeView->SetSegmentedBarGraph(SegmentedBarGraph.ToWeakPtr());
	ObjectDetailsView->SetParentMemoryView(SharedThis(this));

	if (AssetInfoProvider)
	{
		ObjectTableTreeView->SetAssetInfoProvider(AssetInfoProvider);
		ObjectDetailsView->SetAssetInfoProvider(AssetInfoProvider);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemoryView::OnClose()
{
	if (ObjectDetailsView.IsValid())
	{
		//ObjectDetailsView->OnClose();
		ObjectDetailsView.Reset();
	}
	if (ObjectTableTreeView.IsValid())
	{
		ObjectTableTreeView->OnClose();
		ObjectTableTreeView.Reset();
	}
	SegmentedBarGraph.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemoryView::SetAssetInfoProvider(TSharedPtr<IAssetInfoProvider> InAssetInfoProvider)
{
	AssetInfoProvider = InAssetInfoProvider;

	if (AssetInfoProvider)
	{
		if (ObjectTableTreeView)
		{
			ObjectTableTreeView->SetAssetInfoProvider(AssetInfoProvider);
		}

		if (ObjectDetailsView)
		{
			ObjectDetailsView->SetAssetInfoProvider(AssetInfoProvider);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
