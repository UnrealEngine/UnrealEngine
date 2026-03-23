// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMemoryView.h"

#include "Widgets/Layout/SSplitter.h"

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
	SAssignNew(ObjectDetailsView, SObjectDetailsView, SharedThis(this));
	SAssignNew(ObjectTableTreeView, SObjectTableTreeView, ObjectDetailsView);

	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Horizontal)

		+ SSplitter::Slot()
		.Value(0.6f)
		[
			ObjectTableTreeView.ToSharedRef()
		]

		+ SSplitter::Slot()
		.Value(0.4f)
		[
			ObjectDetailsView.ToSharedRef()
		]
	];
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemoryView::OnClose()
{
	if (ObjectTableTreeView.IsValid())
	{
		ObjectTableTreeView->OnClose();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
