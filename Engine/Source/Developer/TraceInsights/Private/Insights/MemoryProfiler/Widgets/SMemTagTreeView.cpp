// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMemTagTreeView.h"

#include "DesktopPlatformModule.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "SlateOptMacros.h"
#include "Styling/StyleColors.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSegmentedControl.h"

// TraceInsightsCore
#include "InsightsCore/Common/Stopwatch.h"
#include "InsightsCore/Table/ViewModels/Table.h"

// TraceInsights
#include "Insights/InsightsStyle.h"
#include "Insights/MemoryProfiler/MemoryProfilerManager.h"
#include "Insights/MemoryProfiler/ViewModels/MemorySharedState.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTag.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTracker.h"
#include "Insights/MemoryProfiler/ViewModels/MemTagNode.h"
#include "Insights/MemoryProfiler/ViewModels/MemTagTableViewPresets.h"
#include "Insights/MemoryProfiler/Widgets/SMemoryProfilerWindow.h"
#include "Insights/TimingProfiler/ViewModels/TimeMarker.h"
#include "Insights/Widgets/STimingView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::MemoryProfiler::SMemTagTreeView"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

SMemTagTreeView::SMemTagTreeView()
{
	bRunInAsyncMode = true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SMemTagTreeView::~SMemTagTreeView()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::Construct(const FArguments& InArgs, TSharedPtr<SMemoryProfilerWindow> InProfilerWindow)
{
	check(InProfilerWindow.IsValid());
	ProfilerWindowWeakPtr = InProfilerWindow;

	TSharedRef<FMemTagTable> TablePtr = MakeShared<FMemTagTable>();
	TablePtr->Reset();
	TablePtr->SetDisplayName(FText::FromString(TEXT("LLM Tags")));

	ConstructWidget(TablePtr);

	// Apply the default preset.
	ApplyViewPreset(*(*GetAvailableViewPresets())[0]);

	UpdateSelectionStatsText();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedPtr<SWidget> SMemTagTreeView::ConstructFilterToolbar()
{
	FSlimHorizontalToolBarBuilder ToolbarBuilder(TSharedPtr<const FUICommandList>(), FMultiBoxCustomization::None);
	ToolbarBuilder.SetStyle(&FInsightsStyle::Get(), "SecondaryToolbar");

	ToolbarBuilder.BeginSection("Filters");
	{
		// Filter Trackers
		ToolbarBuilder.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateSP(this, &SMemTagTreeView::MakeTrackersMenu),
			LOCTEXT("TrackersMenuText", "Trackers"),
			LOCTEXT("TrackersMenuToolTip", "Filter list of LLM tags by tracker."),
			FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.Filter.ToolBar"),
			false
		);

		// Select Tag Set
		ToolbarBuilder.AddWidget(
			SNew(SComboBox<TSharedPtr<FMemoryTagSetId>>)
			.ToolTipText(LOCTEXT("TagSetToolTip", "Select the LLM tag set."))
			.OptionsSource(&AvailableTagSets)
			.OnSelectionChanged(this, &SMemTagTreeView::TagSet_OnSelectionChanged)
			.OnGenerateWidget(this, &SMemTagTreeView::TagSet_OnGenerateWidget)
			[
				SNew(STextBlock)
				.Text(this, &SMemTagTreeView::TagSet_GetSelectedText)
			]);
	}
	ToolbarBuilder.EndSection();

	return SNew(SHorizontalBox)

	+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			ConstructSearchBox()
		]

	+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		.VAlign(VAlign_Center)
		[
			ConstructFilterConfiguratorButton()
		]

	+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(-2.0f, 0.0f, -6.0f, 0.0f)
		.VAlign(VAlign_Center)
		[
			ToolbarBuilder.MakeWidget()
		];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedPtr<SWidget> SMemTagTreeView::ConstructToolbar()
{
	TSharedPtr<SHorizontalBox> Box = SNew(SHorizontalBox);

	ConstructViewPreset(Box);

	return Box;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedPtr<SWidget> SMemTagTreeView::ConstructExtraToolbar()
{
	return ConstructTracksMiniToolbar();
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SMemTagTreeView::MakeTrackersMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, nullptr);

	MenuBuilder.BeginSection("Trackers"/*, LOCTEXT("ContextMenu_Section_Trackers", "Trackers")*/);
	CreateTrackersMenuSection(MenuBuilder);
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::CreateTrackersMenuSection(FMenuBuilder& MenuBuilder)
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
		const TArray<TSharedPtr<FMemoryTracker>>& Trackers = SharedState.GetTrackers();
		for (const TSharedPtr<FMemoryTracker>& Tracker : Trackers)
		{
			const FMemoryTrackerId TrackerId = Tracker->GetId();
			MenuBuilder.AddMenuEntry(
				FText::FromString(Tracker->GetName()),
				TAttribute<FText>(),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &SMemTagTreeView::ToggleTracker, TrackerId),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &SMemTagTreeView::IsTrackerChecked, TrackerId)),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::ToggleTracker(FMemoryTrackerId InTrackerId)
{
	TrackersFilter ^= FMemoryTracker::AsFlag(InTrackerId);
	OnNodeFilteringChanged();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::IsTrackerChecked(FMemoryTrackerId InTrackerId) const
{
	return (TrackersFilter & FMemoryTracker::AsFlag(InTrackerId)) != 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::TagSet_OnSelectionChanged(TSharedPtr<FMemoryTagSetId> NewTagSet, ESelectInfo::Type SelectInfo)
{
	if (NewTagSet.IsValid())
	{
		TagSetFilter = *NewTagSet;
		OnNodeFilteringChanged();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SMemTagTreeView::TagSet_OnGenerateWidget(TSharedPtr<FMemoryTagSetId> InTagSet) const
{
	FText TagSetName;
	if (InTagSet.IsValid())
	{
		TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
		if (ProfilerWindow.IsValid())
		{
			FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
			const FMemoryTagSet* TagSet = SharedState.GetTagSetById(*InTagSet);
			if (TagSet)
			{
				TagSetName = FText::FromString(TagSet->GetName());
			}
		}

		if (TagSetName.IsEmpty())
		{
			TagSetName = FText::AsNumber((int64)(*InTagSet));
		}
	}

	return SNew(STextBlock)
		.Text(TagSetName);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SMemTagTreeView::TagSet_GetSelectedText() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
		const FMemoryTagSet* TagSet = SharedState.GetTagSetById(TagSetFilter);
		if (TagSet)
		{
			return FText::FromString(TagSet->GetName());
		}
	}
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> SMemTagTreeView::ConstructTracksMiniToolbar()
{
	TSharedRef<SWidget> Widget = SNew(SHorizontalBox)

	+ SHorizontalBox::Slot()
	.VAlign(VAlign_Center)
	.Padding(FMargin(0.0f, 0.0f, 0.0f, 0.0f))
	.AutoWidth()
	[
		SNew(SButton)
		.ToolTipText(LOCTEXT("HideAll_ToolTip", "Remove memory graph tracks for all LLM tags."))
		.OnClicked(this, &SMemTagTreeView::HideAllTracks_OnClicked)
		.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
		.ContentPadding(FMargin(2.0f, 2.0f, 2.0f, 2.0f))
		[
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				//.ColorAndOpacity(FSlateColor::UseForeground())
				.ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.5f, 0.5f, 1.0f)))
				.Image(FInsightsStyle::Get().GetBrush("Icons.RemoveAllMemTagGraphs"))
			]
		]
	]

	+ SHorizontalBox::Slot()
	.VAlign(VAlign_Center)
	.Padding(FMargin(0.0f, 0.0f, 0.0f, 0.0f))
	.AutoWidth()
	[
		SNew(SButton)
		.ToolTipText(LOCTEXT("ShowAll_ToolTip", "Create memory graph tracks for all visible (filtered) LLM tags."))
		.OnClicked(this, &SMemTagTreeView::ShowAllTracks_OnClicked)
		.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
		.ContentPadding(FMargin(2.0f, 2.0f, 2.0f, 2.0f))
		[
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				//.ColorAndOpacity(FSlateColor::UseForeground())
				.ColorAndOpacity(FSlateColor(FLinearColor(0.5f, 1.0f, 0.5f, 1.0f)))
				.Image(FInsightsStyle::Get().GetBrush("Icons.AddAllMemTagGraphs"))
			]
		]
	]

	+ SHorizontalBox::Slot()
	.VAlign(VAlign_Center)
	.HAlign(HAlign_Right)
	.Padding(FMargin(0.0f, 0.0f, 0.0f, 0.0f))
	[
		SNew(SSegmentedControl<uint32>)
		.OnValueChanged_Lambda([this](uint32 InValue)
			{
				TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
				if (ProfilerWindow.IsValid())
				{
					FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
					SharedState.SetTrackHeightMode((EMemoryTrackHeightMode)InValue);
				}
			})
		.Value_Lambda([this]
			{
				TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
				if (ProfilerWindow.IsValid())
				{
					FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
					return (uint32)SharedState.GetTrackHeightMode();
				}
				return (uint32)EMemoryTrackHeightMode::Medium;
			})
		+ SSegmentedControl<uint32>::Slot((uint32)EMemoryTrackHeightMode::Small)
		.Icon(FInsightsStyle::GetBrush("Icons.SizeSmall"))
		.ToolTip(LOCTEXT("SmallHeight_ToolTip", "Change height of LLM Tag Graph tracks to Small."))
		+ SSegmentedControl<uint32>::Slot((uint32)EMemoryTrackHeightMode::Medium)
		.Icon(FInsightsStyle::GetBrush("Icons.SizeMedium"))
		.ToolTip(LOCTEXT("MediumHeight_ToolTip", "Change height of LLM Tag Graph tracks to Medium."))
		+ SSegmentedControl<uint32>::Slot((uint32)EMemoryTrackHeightMode::Large)
		.Icon(FInsightsStyle::GetBrush("Icons.SizeLarge"))
		.ToolTip(LOCTEXT("LargeHeight_ToolTip", "Change height of LLM Tag Graph tracks to Large."))
	];

	return Widget;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedPtr<SWidget> SMemTagTreeView::ConstructFooter()
{
	return
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SMemTagTreeView::GetNumSelectedTagsText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SMemTagTreeView::GetSelectedTagsText)
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(" (A: ")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedTagsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SMemTagTreeView::GetSelectionSizeAText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(", B: ")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedTagsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SMemTagTreeView::GetSelectionSizeBText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(", B-A: ")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedTagsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SMemTagTreeView::GetSelectionDiffText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(")")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedTagsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f);
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::UpdateSelectionStatsText()
{
	TArray<FTableTreeNodePtr> SelectedNodes;
	const int32 NumSelectedNodes = TreeView->GetSelectedItems(SelectedNodes);

	if (NumSelectedNodes > 0)
	{
		int64 TotalCount = 0;
		int64 TotalSizeA = 0;
		int64 TotalSizeB = 0;
		for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
		{
			if (SelectedNode->Is<FMemTagNode>())
			{
				const FMemTagNode& MemTagNode = SelectedNode->As<FMemTagNode>();
				++TotalCount;
				TotalSizeA += MemTagNode.GetStats().SizeA;
				TotalSizeB += MemTagNode.GetStats().SizeB;
			}
		}

		FNumberFormattingOptions FormattingOptionsMem;
		FormattingOptionsMem.MaximumFractionalDigits = 2;

		NumSelectedTagsText = FText::AsNumber(TotalCount);
		SelectedTagsText = FText::Format(LOCTEXT("SelectionStatsFmt", "selected {0}|plural(one=tag,other=tags)"), FText::AsNumber(TotalCount));
		SelectionSizeAText = TotalSizeA == 0 ? FText::FromString(TEXT("0")) : FText::AsMemory(TotalSizeA, &FormattingOptionsMem);
		SelectionSizeBText = TotalSizeB == 0 ? FText::FromString(TEXT("0")) : FText::AsMemory(TotalSizeB, &FormattingOptionsMem);
		SelectionDiffText = TotalSizeA == TotalSizeB ? FText::FromString(TEXT("0")) : FText::AsMemory(TotalSizeB - TotalSizeA, &FormattingOptionsMem);
	}
	else
	{
		NumSelectedTagsText = FText::GetEmpty();
		SelectedTagsText = LOCTEXT("NoSelectionStats", "No LLM tag selected");
		SelectionSizeAText = FText::GetEmpty();
		SelectionSizeBText = FText::GetEmpty();
		SelectionDiffText = FText::GetEmpty();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::TreeView_OnSelectionChanged(FTableTreeNodePtr SelectedItem, ESelectInfo::Type SelectInfo)
{
	UpdateSelectionStatsText();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::TreeView_OnMouseButtonDoubleClick(FTableTreeNodePtr NodePtr)
{
	if (NodePtr->IsGroup())
	{
		const bool bIsGroupExpanded = TreeView->IsItemExpanded(NodePtr);
		TreeView->SetItemExpansion(NodePtr, !bIsGroupExpanded);
	}
	else if (NodePtr->Is<FMemTagNode>())
	{
		FMemTagNode& MemTagNode = NodePtr->As<FMemTagNode>();
		if (MemTagNode.IsValidMemTag())
		{
			TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
			if (ProfilerWindow.IsValid())
			{
				FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
				const FMemoryTrackerId MemTrackerId = MemTagNode.GetMemTrackerId();
				const FMemoryTagId MemTagId = MemTagNode.GetMemTagId();
				TSharedPtr<FMemoryGraphTrack> GraphTrack = SharedState.GetMemTagGraphTrack(MemTrackerId, MemTagId);
				if (!GraphTrack.IsValid())
				{
					SharedState.CreateMemTagGraphTrack(MemTrackerId, MemTagId);
				}
				else
				{
					SharedState.RemoveMemTagGraphTrack(MemTrackerId, MemTagId);
				}
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Grouping
////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::InternalCreateGroupings()
{
	STableTreeView::InternalCreateGroupings();

	int32 Index = 1; // after the Flat ("All") grouping

#if 0
	// Creates one group for each tag type.
	class FMemTagGroupingByTagType : public
	{
		{
			TMap<EMemTagNodeType, FMemTagNodePtr> GroupNodeSet;
			for (const FMemTagNodePtr& NodePtr : MemTagNodes)
			{
				const EMemTagNodeType NodeType = NodePtr->GetType();
				FMemTagNodePtr GroupPtr = GroupNodeSet.FindRef(NodeType);
				if (!GroupPtr)
				{
					const FName GroupName = *MemTagNodeTypeHelper::ToText(NodeType).ToString();
					GroupPtr = GroupNodeSet.Add(NodeType, MakeShared<FMemTagNode>(GroupName));
				}
				GroupPtr->AddChildAndSetParent(NodePtr);
				TreeView->SetItemExpansion(GroupPtr, true);
			}
			GroupNodeSet.KeySort([](const EMemTagNodeType& A, const EMemTagNodeType& B) { return A < B; }); // sort groups by type
			GroupNodeSet.GenerateValueArray(GroupNodes);
		}
	};
	AvailableGroupings.Insert(MakeShared<FMemTagGroupingByTagType>(), Index++);
#endif

#if 0
	// Creates one group for one letter.
	class FMemTagGroupingByName : public
	{
		{
			TMap<TCHAR, FMemTagNodePtr> GroupNodeSet;
			for (const FMemTagNodePtr& NodePtr : MemTagNodes)
			{
				FString FirstLetterStr(NodePtr->GetName().GetPlainNameString().Left(1).ToUpper());
				const TCHAR FirstLetter = FirstLetterStr[0];
				FMemTagNodePtr GroupPtr = GroupNodeSet.FindRef(FirstLetter);
				if (!GroupPtr)
				{
					const FName GroupName(FirstLetterStr);
					GroupPtr = GroupNodeSet.Add(FirstLetter, MakeShared<FMemTagNode>(GroupName));
				}
				GroupPtr->AddChildAndSetParent(NodePtr);
			}
			GroupNodeSet.KeySort([](const TCHAR& A, const TCHAR& B) { return A < B; }); // sort groups alphabetically
			GroupNodeSet.GenerateValueArray(GroupNodes);
		}
	};
	AvailableGroupings.Insert(MakeShared<FMemTagGroupingByName>(), Index++);
#endif

#if 0
	// Groups LLM tags by tracker.
	class FMemTagGroupingByTracker : public
	{
		{
			TMap<FMemoryTrackerId, FMemTagNodePtr> GroupNodeSet;
			for (const FMemTagNodePtr& NodePtr : MemTagNodes)
			{
				FMemoryTrackerId TrackerId = NodePtr->GetMemTrackerId();
				FMemTagNodePtr GroupPtr = GroupNodeSet.FindRef(TrackerId);
				if (!GroupPtr)
				{
					const FName GroupName = *NodePtr->GetTrackerText().ToString();
					GroupPtr = GroupNodeSet.Add(TrackerId, MakeShared<FMemTagNode>(GroupName));
				}
				GroupPtr->AddChildAndSetParent(NodePtr);
				TreeView->SetItemExpansion(GroupPtr, true);
			}
			GroupNodeSet.GenerateValueArray(GroupNodes);
		}
	};
	AvailableGroupings.Insert(MakeShared<FMemTagGroupingByTracker>(), Index++);
#endif

#if 0
	// Groups LLM tags by their hierarchy.
	class FMemTagGroupingByHierarchy : public
	{
		{
			TMap<FName, FMemTagNodePtr> GroupNodeSet;
			for (const FMemTagNodePtr& NodePtr : MemTagNodes)
			{
				const FName GroupName = NodePtr->GetParentTagNode() ? NodePtr->GetParentTagNode()->GetName() : FName(TEXT("<LLM>"));
				FMemTagNodePtr GroupPtr = GroupNodeSet.FindRef(GroupName);
				if (!GroupPtr)
				{
					GroupPtr = GroupNodeSet.Add(GroupName, MakeShared<FMemTagNode>(GroupName));
				}
				GroupPtr->AddChildAndSetParent(NodePtr);
				TreeView->SetItemExpansion(GroupPtr, true);
			}
			GroupNodeSet.GenerateValueArray(GroupNodes);
		}
	};
	AvailableGroupings.Insert(MakeShared<FMemTagGroupingByHierarchy>(), Index++);
#endif
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::InitAvailableViewPresets()
{
	AvailableViewPresets.Add(FMemTagTableViewPresets::CreateDefaultViewPreset(*this));
	AvailableViewPresets.Add(FMemTagTableViewPresets::CreateDiffViewPreset(*this));
	AvailableViewPresets.Add(FMemTagTableViewPresets::CreateMinMaxViewPreset(*this));

	SelectedViewPreset = AvailableViewPresets[0];
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::Reset()
{
	StatsStartTime = 0.0;
	StatsEndTime = 0.0;

	STableTreeView::Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	STableTreeView::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// We need to check if the list of LLM tags has changed.
	// But, ensure we do not check too often.
	static uint64 NextTimestamp = 0;
	uint64 Time = FPlatformTime::Cycles64();
	if (Time > NextTimestamp)
	{
		RebuildTree(false);

		UpdateStats();

		// 1000 tags --> check each 120ms
		// 10000 tags --> check each 300ms
		// 100000 tags --> check each 2.1s
		const double WaitTimeSec = 0.1 + FilteredNodesPtr->Num() / 50000.0;
		const uint64 WaitTime = static_cast<uint64>(WaitTimeSec / FPlatformTime::GetSecondsPerCycle64());
		NextTimestamp = Time + WaitTime;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::RebuildTree(bool bResync)
{
	FStopwatch Stopwatch;
	Stopwatch.Start();

	FStopwatch SyncStopwatch;
	SyncStopwatch.Start();

	bool bListHasChanged = false;

	if (bResync)
	{
		TableRowNodes.Empty();
		LastMemoryTagListSerialNumber = 0;
		MemTagNodesIdMap.Empty();
		bListHasChanged = true;
	}

	const int32 PreviousNodeCount = TableRowNodes.Num();

	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
		const FMemoryTagList& TagList = SharedState.GetTagList();

		if (LastMemoryTagListSerialNumber != TagList.GetSerialNumber())
		{
			LastMemoryTagListSerialNumber = TagList.GetSerialNumber();

			const TArray<FMemoryTag*>& MemTags = TagList.GetTags();
			const int32 MemTagCount = MemTags.Num();

			TableRowNodes.Empty(MemTagCount);
			MemTagNodesIdMap.Empty(MemTagCount);
			bListHasChanged = true;

			TSharedPtr<FMemTagTable> ParentMemTagTable = GetMemTagTable();

			for (FMemoryTag* MemTagPtr : MemTags)
			{
				check(MemTagPtr);
				FMemTagNodePtr MemTagNodePtr = MakeShared<FMemTagNode>(ParentMemTagTable, *MemTagPtr);
				TableRowNodes.Add(MemTagNodePtr);
				MemTagNodesIdMap.Add(MemTagPtr->GetId(), MemTagNodePtr);
			}

			// Resolve pointers to parent tags.
			for (FTableTreeNodePtr& NodePtr : TableRowNodes)
			{
				check(NodePtr->Is<FMemTagNode>());
				FMemTagNode& MemTagNode = NodePtr->As<FMemTagNode>();
				check(MemTagNode.GetMemTag() != nullptr);
				FMemoryTag& MemTag = *MemTagNode.GetMemTag();
				FMemTagNodePtr ParentNodePtr = MemTagNodesIdMap.FindRef(MemTag.GetParentId());
				if (ParentNodePtr)
				{
					check(ParentNodePtr != NodePtr);
					MemTagNode.SetParentTagNode(ParentNodePtr);
				}
			}
		}

		const auto& TagSets = SharedState.GetTagSets();
		if (AvailableTagSets.Num() != TagSets.Num())
		{
			AvailableTagSets.Reset();
			for (const auto& TagSet : TagSets)
			{
				AvailableTagSets.Add(MakeShared<FMemoryTagSetId>(TagSet->GetId()));
			}
		}
	}

	SyncStopwatch.Stop();

	if (bListHasChanged)
	{
		// Save selection.
		TArray<FTableTreeNodePtr> SelectedItems;
		TreeView->GetSelectedItems(SelectedItems);

		UpdateTree();
		UpdateStats();

		TreeView->RebuildList();

		// Restore selection.
		if (SelectedItems.Num() > 0)
		{
			TreeView->ClearSelection();
			for (FTableTreeNodePtr& NodePtr : SelectedItems)
			{
				if (!NodePtr->Is<FMemTagNode>())
				{
					NodePtr.Reset();
					continue;
				}
				NodePtr = GetMemTagNode(NodePtr->As<FMemTagNode>().GetMemTagId());
			}
			SelectedItems.RemoveAll([](const FTableTreeNodePtr& NodePtr) { return !NodePtr.IsValid(); });
			if (SelectedItems.Num() > 0)
			{
				TreeView->SetItemSelection(SelectedItems, true);
				TreeView->RequestScrollIntoView(SelectedItems.Last());
			}
		}
	}

	Stopwatch.Stop();
	const double TotalTime = Stopwatch.GetAccumulatedTime();
	if (TotalTime > 0.01)
	{
		const double SyncTime = SyncStopwatch.GetAccumulatedTime();
		UE_LOG(LogMemoryProfiler, Log, TEXT("[LLM Tags] Tree view rebuilt in %.4fs (sync: %.4fs + update: %.4fs) --> %d tags (%d added)"),
			TotalTime, SyncTime, TotalTime - SyncTime, TableRowNodes.Num(), TableRowNodes.Num() - PreviousNodeCount);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::UpdateStats()
{
	bool bShouldUpdateStats = false;

	FStopwatch AggregationStopwatch;
	FStopwatch Stopwatch;
	Stopwatch.Start();

	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		const TSharedRef<TimingProfiler::FTimeMarker>& MarkerA = ProfilerWindow->GetCustomTimeMarker(0);
		if (TimeMarkerA != MarkerA->GetTime())
		{
			TimeMarkerA = MarkerA->GetTime();
			bShouldUpdateStats = true;
		}

		const TSharedRef<TimingProfiler::FTimeMarker>& MarkerB = ProfilerWindow->GetCustomTimeMarker(1);
		if (TimeMarkerB != MarkerB->GetTime())
		{
			TimeMarkerB = MarkerB->GetTime();
			bShouldUpdateStats = true;
		}

		TSharedPtr<TimingProfiler::STimingView> TimingView = ProfilerWindow->GetTimingView();
		if (TimingView)
		{
			double SelectionStartTime = TimingView->GetSelectionStartTime();
			double SelectionEndTime = TimingView->GetSelectionEndTime();
			if (SelectionStartTime < SelectionEndTime)
			{
				if (StatsStartTime != SelectionStartTime)
				{
					StatsStartTime = SelectionStartTime;
					bShouldUpdateStats = true;
				}
				if (StatsEndTime != SelectionEndTime)
				{
					StatsEndTime = SelectionEndTime;
					bShouldUpdateStats = true;
				}
			}
		}

		if (bShouldUpdateStats)
		{
			UpdateStatsInternal();

			bool bShouldUpdateTreeWithStats = false; // TODO: UI toggle (advanced setting)
			if (bShouldUpdateTreeWithStats)
			{
				UpdateTree();
			}
		}
	}

	Stopwatch.Stop();
	const double TotalTime = Stopwatch.GetAccumulatedTime();
	if (TotalTime > 0.01)
	{
		UE_LOG(LogMemoryProfiler, Log, TEXT("[LLM Tags] Aggregated stats updated in %.4fs"), TotalTime);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::UpdateStatsInternal()
{
	if (!Session)
	{
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
	const TraceServices::IMemoryProvider* MemoryProvider = TraceServices::ReadMemoryProvider(*Session.Get());
	if (MemoryProvider)
	{
		for (const FTableTreeNodePtr& NodePtr : TableRowNodes)
		{
			if (!NodePtr->Is<FMemTagNode>())
			{
				continue;
			}
			FMemTagNode& MemTagNode = NodePtr->As<FMemTagNode>();
			MemTagNode.ResetAggregatedStats();

			FMemoryTag* MemTag = MemTagNode.GetMemTag();
			if (!MemTag)
			{
				continue;
			}

			FMemTagStats CurrentStats;

			CurrentStats.SizeA = std::numeric_limits<int64>::max();
			MemoryProvider->EnumerateTagSamples(MemTag->GetTrackerId(), MemTag->GetId(), TimeMarkerA, TimeMarkerA, true,
				[&CurrentStats](double Time, double Duration, const TraceServices::FMemoryTagSample& Sample)
				{
					if (CurrentStats.SizeA == std::numeric_limits<int64>::max())
					{
						CurrentStats.SizeA = Sample.Value;
					}
				});
			if (CurrentStats.SizeA != std::numeric_limits<int64>::max())
			{
				MemTagNode.GetStats().SizeA = CurrentStats.SizeA;
			}

			CurrentStats.SizeB = std::numeric_limits<int64>::max();
			MemoryProvider->EnumerateTagSamples(MemTag->GetTrackerId(), MemTag->GetId(), TimeMarkerB, TimeMarkerB, true,
				[&CurrentStats](double Time, double Duration, const TraceServices::FMemoryTagSample& Sample)
				{
					if (CurrentStats.SizeB == std::numeric_limits<int64>::max())
					{
						CurrentStats.SizeB = Sample.Value;
					}
				});
			if (CurrentStats.SizeB != std::numeric_limits<int64>::max())
			{
				MemTagNode.GetStats().SizeB = CurrentStats.SizeB;
			}

			CurrentStats.SampleCount = 0;
			CurrentStats.SizeMin = std::numeric_limits<int64>::max();
			CurrentStats.SizeMax = std::numeric_limits<int64>::min();
			MemoryProvider->EnumerateTagSamples(MemTag->GetTrackerId(), MemTag->GetId(), StatsStartTime, StatsEndTime, false,
				[&CurrentStats](double Time, double Duration, const TraceServices::FMemoryTagSample& Sample)
				{
					CurrentStats.SampleCount++;
					if (Sample.Value < CurrentStats.SizeMin)
					{
						CurrentStats.SizeMin = Sample.Value;
					}
					if (Sample.Value > CurrentStats.SizeMax)
					{
						CurrentStats.SizeMax = Sample.Value;
					}
					CurrentStats.SizeAverage += Sample.Value;
				});
			if (CurrentStats.SampleCount != 0)
			{
				MemTagNode.GetStats().SampleCount = CurrentStats.SampleCount;
				MemTagNode.GetStats().SizeMin = CurrentStats.SizeMin;
				MemTagNode.GetStats().SizeMax = CurrentStats.SizeMax;
				MemTagNode.GetStats().SizeAverage = CurrentStats.SizeAverage / CurrentStats.SampleCount;
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::ExtendMenu(TSharedRef<FExtender> Extender)
{
	Extender->AddMenuExtension("Misc", EExtensionHook::Before, nullptr, FMenuExtensionDelegate::CreateSP(this, &SMemTagTreeView::ExtendMenuBeforeMisc));
	Extender->AddMenuExtension("Misc", EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateSP(this, &SMemTagTreeView::ExtendMenuAfterMisc));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::ExtendMenuBeforeMisc(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("Memory Tag", LOCTEXT("ContextMenu_Section_MemoryTag", "Memory Tag"));
	{
		MenuBuilder.AddSubMenu
		(
			LOCTEXT("ContextMenu_CreateGraphTracks_SubMenu", "Create Graph Tracks"),
			LOCTEXT("ContextMenu_CreateGraphTracks_SubMenu_Desc", "Create memory graph tracks."),
			FNewMenuDelegate::CreateSP(this, &SMemTagTreeView::ExtendMenuCreateGraphTracks),
			false,
			FSlateIcon()
		);

		MenuBuilder.AddSubMenu
		(
			LOCTEXT("ContextMenu_RemoveGraphTracks_SubMenu", "Remove Graph Tracks"),
			LOCTEXT("ContextMenu_RemoveGraphTracks_SubMenu_Desc", "Remove memory graph tracks."),
			FNewMenuDelegate::CreateSP(this, &SMemTagTreeView::ExtendMenuRemoveGraphTracks),
			false,
			FSlateIcon()
		);

		FUIAction Action_GenerateColorForSelectedMemTags
		(
			FExecuteAction::CreateSP(this, &SMemTagTreeView::GenerateColorForSelectedMemTags),
			FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanGenerateColorForSelectedMemTags)
		);
		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_GenerateColorForSelectedMemTags", "Generate New Color"),
			LOCTEXT("ContextMenu_GenerateColorForSelectedMemTags_Desc", "Generate new color for selected LLM tag(s)."),
			FSlateIcon(),
			Action_GenerateColorForSelectedMemTags,
			NAME_None,
			EUserInterfaceActionType::Button
		);

		FUIAction Action_EditColorForSelectedMemTags
		(
			FExecuteAction::CreateSP(this, &SMemTagTreeView::EditColorForSelectedMemTags),
			FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanEditColorForSelectedMemTags)
		);
		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_EditColorForSelectedMemTags", "Edit Color..."),
			LOCTEXT("ContextMenu_EditColorForSelectedMemTags_Desc", "Edit color for selected LLM tag(s)."),
			FSlateIcon(),
			Action_EditColorForSelectedMemTags,
			NAME_None,
			EUserInterfaceActionType::Button
		);
	}
	MenuBuilder.EndSection();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::ExtendMenuCreateGraphTracks(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("CreateGraphTracks");
	{
		// Create memory graph tracks for selected LLM tag(s)
		FUIAction Action_CreateGraphTracksForSelectedMemTags
		(
			FExecuteAction::CreateSP(this, &SMemTagTreeView::CreateGraphTracksForSelectedMemTags),
			FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanCreateGraphTracksForSelectedMemTags)
		);
		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_CreateGraphTracksForSelectedMemTags", "Selected"),
			LOCTEXT("ContextMenu_CreateGraphTracksForSelectedMemTags_Desc", "Create memory graph tracks for selected LLM tag(s)."),
			FSlateIcon(),
			Action_CreateGraphTracksForSelectedMemTags,
			NAME_None,
			EUserInterfaceActionType::Button
		);

		// Create memory graph tracks for filtered LLM tags
		FUIAction Action_CreateGraphTracksForFilteredMemTags
		(
			FExecuteAction::CreateSP(this, &SMemTagTreeView::CreateGraphTracksForFilteredMemTags),
			FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanCreateGraphTracksForFilteredMemTags)
		);
		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_CreateGraphTracksForFilteredMemTags", "Filtered"),
			LOCTEXT("ContextMenu_CreateGraphTracksForFilteredMemTags_Desc", "Create memory graph tracks for all visible (filtered) LLM tags."),
			FSlateIcon(),
			Action_CreateGraphTracksForFilteredMemTags,
			NAME_None,
			EUserInterfaceActionType::Button
		);

		// Create memory graph tracks for all LLM tags
		FUIAction Action_CreateAllGraphTracks
		(
			FExecuteAction::CreateSP(this, &SMemTagTreeView::CreateAllGraphTracks),
			FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanCreateAllGraphTracks)
		);
		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_CreateAllGraphTracks", "All"),
			LOCTEXT("ContextMenu_CreateAllGraphTracks_Desc", "Create memory graph tracks for all LLM tags."),
			FSlateIcon(),
			Action_CreateAllGraphTracks,
			NAME_None,
			EUserInterfaceActionType::Button
		);
	}
	MenuBuilder.EndSection();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::ExtendMenuRemoveGraphTracks(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("RemoveGraphTracks");
	{
		// Remove memory graph tracks for selected LLM tag(s)
		FUIAction Action_RemoveGraphTracksForSelectedMemTags
		(
			FExecuteAction::CreateSP(this, &SMemTagTreeView::RemoveGraphTracksForSelectedMemTags),
			FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanRemoveGraphTracksForSelectedMemTags)
		);
		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_RemoveGraphTracksForSelectedMemTags", "Selected"),
			LOCTEXT("ContextMenu_RemoveGraphTracksForSelectedMemTags_Desc", "Remove memory graph tracks for selected LLM tag(s)."),
			FSlateIcon(),
			Action_RemoveGraphTracksForSelectedMemTags,
			NAME_None,
			EUserInterfaceActionType::Button
		);

		// Remove memory graph tracks for all LLM tags
		FUIAction Action_RemoveAllGraphTracks
		(
			FExecuteAction::CreateSP(this, &SMemTagTreeView::RemoveAllGraphTracks),
			FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanRemoveAllGraphTracks)
		);
		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_RemoveAllGraphTracks", "All"),
			LOCTEXT("ContextMenu_RemoveAllGraphTracks_Desc", "Remove memory graph tracks for all LLM tags."),
			FSlateIcon(),
			Action_RemoveAllGraphTracks,
			NAME_None,
			EUserInterfaceActionType::Button
		);
	}
	MenuBuilder.EndSection();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::ExtendMenuAfterMisc(FMenuBuilder& MenuBuilder)
{
	FUIAction Action_LoadReportXML
	(
		FExecuteAction::CreateSP(this, &SMemTagTreeView::LoadReportXML),
		FCanExecuteAction::CreateSP(this, &SMemTagTreeView::CanLoadReportXML)
	);
	MenuBuilder.AddMenuEntry
	(
		LOCTEXT("ContextMenu_LoadReportXML", "Load Report XML..."),
		LOCTEXT("ContextMenu_LoadReportXML_Desc", "Load LLMReportTypes.xml"),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.FolderOpen"),
		Action_LoadReportXML,
		NAME_None,
		EUserInterfaceActionType::Button
	);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::HasCustomNodeFilter() const
{
	return TrackersFilter != uint64(-1) ||
		   TagSetFilter != FMemoryTagSet::InvalidTagSetId;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::FilterNodeCustom(const FTableTreeNode& InNode) const
{
	if (InNode.Is<FMemTagNode>())
	{
		const FMemTagNode& MemTagNode = InNode.As<FMemTagNode>();
		if (FMemoryTracker::IsValidTrackerId(MemTagNode.GetMemTrackerId()) &&
			((FMemoryTracker::AsFlag(MemTagNode.GetMemTrackerId()) & TrackersFilter) == 0))
		{
			return false;
		}
		if (MemTagNode.GetMemTagSetId() != TagSetFilter)
		{
			return false;
		}
	}
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::SelectMemTagNode(FMemoryTagId MemTagId)
{
	FMemTagNodePtr NodePtr = GetMemTagNode(MemTagId);
	if (NodePtr)
	{
		TreeView->SetSelection(NodePtr);
		TreeView->RequestScrollIntoView(NodePtr);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Load Report XML button action
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanLoadReportXML() const
{
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::LoadReportXML()
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		TArray<FString> OutFiles;
		bool bOpened = false;

		IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
		if (DesktopPlatform != nullptr)
		{
			FSlateApplication::Get().CloseToolTip();

			const FString DefaultPath(FPaths::RootDir() / TEXT("Engine/Binaries/DotNET/CsvTools"));
			const FString DefaultFile(TEXT("LLMReportTypes.xml"));

			bOpened = DesktopPlatform->OpenFileDialog
			(
				FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
				LOCTEXT("LoadReportXML_FileDesc", "Open the LLMReportTypes.xml file...").ToString(),
				DefaultPath,
				DefaultFile, // Not actually used. See FDesktopPlatformWindows::FileDialogShared implementation. :(
				LOCTEXT("LoadReportXML_FileFilter", "XML files (*.xml)|*.xml|All files (*.*)|*.*").ToString(),
				EFileDialogFlags::None,
				OutFiles
			);
		}

		if (bOpened == true && OutFiles.Num() == 1)
		{
			FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
			SharedState.RemoveAllMemTagGraphTracks();
			SharedState.CreateTracksFromReport(OutFiles[0]);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Button actions re graph tracks
////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SMemTagTreeView::ShowAllTracks_OnClicked()
{
	CreateGraphTracksForFilteredMemTags();
	return FReply::Handled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SMemTagTreeView::HideAllTracks_OnClicked()
{
	RemoveAllGraphTracks();
	return FReply::Handled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::TryCreateGraphTrackForNode(FMemorySharedState& SharedState, const FBaseTreeNode& Node) const
{
	if (Node.Is<FMemTagNode>())
	{
		const FMemTagNode& MemTagNode = Node.As<FMemTagNode>();
		if (MemTagNode.IsValidMemTag())
		{
			const FMemoryTrackerId MemTrackerId = MemTagNode.GetMemTrackerId();
			const FMemoryTagId MemTagId = MemTagNode.GetMemTagId();
			SharedState.CreateMemTagGraphTrack(MemTrackerId, MemTagId);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::TryRemoveGraphTrackForNode(FMemorySharedState& SharedState, const FBaseTreeNode& Node) const
{
	if (Node.Is<FMemTagNode>())
	{
		const FMemTagNode& MemTagNode = Node.As<FMemTagNode>();
		if (MemTagNode.IsValidMemTag())
		{
			const FMemoryTrackerId MemTrackerId = MemTagNode.GetMemTrackerId();
			const FMemoryTagId MemTagId = MemTagNode.GetMemTagId();
			SharedState.RemoveMemTagGraphTrack(MemTrackerId, MemTagId);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Create memory graph tracks for selected LLM tag(s)
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanCreateGraphTracksForSelectedMemTags() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	return ProfilerWindow.IsValid() && TreeView->GetNumItemsSelected() > 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::CreateGraphTracksForSelectedMemTags()
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();

		const TArray<FTableTreeNodePtr> SelectedNodes = TreeView->GetSelectedItems();
		for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
		{
			TryCreateGraphTrackForNode(SharedState, *SelectedNode);

			if (SelectedNode->IsGroup())
			{
				const TArray<FBaseTreeNodePtr>& Children = SelectedNode->GetFilteredChildren();
				for (const FBaseTreeNodePtr& Child : Children)
				{
					TryCreateGraphTrackForNode(SharedState, *Child);
				}
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Create memory graph tracks for filtered LLM tags
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanCreateGraphTracksForFilteredMemTags() const
{
	return FilteredNodesPtr->Num() > 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::CreateGraphTracksForFilteredMemTags()
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();

		for (const FTableTreeNodePtr& FilteredNode : *FilteredNodesPtr)
		{
			TryCreateGraphTrackForNode(SharedState, *FilteredNode);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Create all memory graph tracks for selected LLM tag(s)
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanCreateAllGraphTracks() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	return ProfilerWindow.IsValid();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::CreateAllGraphTracks()
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();

		for (const FTableTreeNodePtr& NodePtr : TableRowNodes)
		{
			// Only create graph tracks for tags of the selected tag set.
			if (NodePtr->Is<FMemTagNode>())
			{
				const FMemTagNode& MemTagNode = NodePtr->As<FMemTagNode>();
				if (MemTagNode.GetMemTagSetId() != TagSetFilter)
				{
					continue;
				}
			}

			TryCreateGraphTrackForNode(SharedState, *NodePtr);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Remove memory graph tracks for selected LLM tag(s)
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanRemoveGraphTracksForSelectedMemTags() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	return ProfilerWindow.IsValid() && TreeView->GetNumItemsSelected() > 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::RemoveGraphTracksForSelectedMemTags()
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();

		const TArray<FTableTreeNodePtr> SelectedNodes = TreeView->GetSelectedItems();
		for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
		{
			TryRemoveGraphTrackForNode(SharedState, *SelectedNode);

			if (SelectedNode->IsGroup())
			{
				const TArray<FBaseTreeNodePtr>& Children = SelectedNode->GetFilteredChildren();
				for (const FBaseTreeNodePtr& Child : Children)
				{
					TryRemoveGraphTrackForNode(SharedState, *Child);
				}
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Remove all graph series
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanRemoveAllGraphTracks() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	return ProfilerWindow.IsValid();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::RemoveAllGraphTracks()
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
		SharedState.RemoveAllMemTagGraphTracks();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Generate new color for selected LLM tag(s)
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanGenerateColorForSelectedMemTags() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	return ProfilerWindow.IsValid() && TreeView->GetNumItemsSelected() > 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::GenerateColorForSelectedMemTags() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		const TArray<FTableTreeNodePtr> SelectedNodes = TreeView->GetSelectedItems();
		for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
		{
			if (SelectedNode->Is<FMemTagNode>())
			{
				FMemTagNode& MemTagNode = SelectedNode->As<FMemTagNode>();
				constexpr bool bSetRandomColor = true;
				SetColorToNode(MemTagNode, FLinearColor(), bSetRandomColor);
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::SetColorToNode(FMemTagNode& MemTagNode, FLinearColor Color, bool bSetRandomColor) const
{
	if (MemTagNode.IsGroup())
	{
		const TArray<FBaseTreeNodePtr>& Children = MemTagNode.GetFilteredChildren();
		for (const FBaseTreeNodePtr& Child : Children)
		{
			if (Child->Is<FMemTagNode>())
			{
				FMemTagNode& ChildMemTagNode = Child->As<FMemTagNode>();
				SetColorToNode(ChildMemTagNode, Color, bSetRandomColor);
			}
		}
		return;
	}

	FMemoryTag* MemTag = MemTagNode.GetMemTag();
	if (!MemTag)
	{
		return;
	}

	if (bSetRandomColor)
	{
		MemTag->SetRandomColor();
		Color = MemTag->GetColor();
	}
	else
	{
		MemTag->SetColor(Color);
	}

	const FLinearColor BorderColor(FMath::Min(Color.R + 0.4f, 1.0f), FMath::Min(Color.G + 0.4f, 1.0f), FMath::Min(Color.B + 0.4f, 1.0f), 1.0f);

	const FMemoryTrackerId MemTrackerId = MemTagNode.GetMemTrackerId();
	const FMemoryTagSetId MemTagSetId = MemTagNode.GetMemTagSetId();
	const FMemoryTagId MemTagId = MemTagNode.GetMemTagId();

	TSharedPtr<FMemoryGraphTrack> MainGraphTrack;
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		FMemorySharedState& SharedState = ProfilerWindow->GetSharedState();
		MainGraphTrack = SharedState.GetMainGraphTrack();
	}

	for (const TSharedPtr<FMemoryGraphTrack>& GraphTrack : MemTag->GetGraphTracks())
	{
		TSharedPtr<FMemTagGraphSeries> MemTagSeries = GraphTrack->GetMemTagSeries(MemTrackerId, MemTagSetId, MemTagId);
		if (MemTagSeries)
		{
			if (GraphTrack == MainGraphTrack)
			{
				MemTagSeries->SetColor(Color, BorderColor, Color.CopyWithNewOpacity(0.1f));
			}
			else
			{
				MemTagSeries->SetColor(Color, BorderColor);
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Edit color for selected LLM tag(s)
////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMemTagTreeView::CanEditColorForSelectedMemTags() const
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	return ProfilerWindow.IsValid() && TreeView->GetNumItemsSelected() > 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::EditColorForSelectedMemTags()
{
	TSharedPtr<SMemoryProfilerWindow> ProfilerWindow = GetProfilerWindow();
	if (ProfilerWindow.IsValid())
	{
		EditableColorValue = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
		const TArray<FTableTreeNodePtr> SelectedNodes = TreeView->GetSelectedItems();
		for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
		{
			if (SelectedNode->Is<FMemTagNode>())
			{
				FMemTagNode& MemTagNode = SelectedNode->As<FMemTagNode>();
				EditableColorValue = MemTagNode.GetColor();
				break;
			}
		}

		FColorPickerArgs PickerArgs;
		{
			PickerArgs.bUseAlpha = true;
			PickerArgs.bOnlyRefreshOnMouseUp = false;
			PickerArgs.bOnlyRefreshOnOk = false;
			PickerArgs.bExpandAdvancedSection = false;
			//PickerArgs.DisplayGamma = TAttribute<float>::Create(TAttribute<float>::FGetter::CreateUObject(GEngine, &UEngine::GetDisplayGamma));
			PickerArgs.OnColorCommitted = FOnLinearColorValueChanged::CreateSP(this, &SMemTagTreeView::SetEditableColor);
			PickerArgs.OnColorPickerCancelled = FOnColorPickerCancelled::CreateSP(this, &SMemTagTreeView::ColorPickerCancelled);
			//PickerArgs.OnInteractivePickBegin = FSimpleDelegate::CreateSP(this, &SMemTagTreeView::InteractivePickBegin);
			//PickerArgs.OnInteractivePickEnd = FSimpleDelegate::CreateSP(this, &SMemTagTreeView::InteractivePickEnd);
			//PickerArgs.OnColorPickerWindowClosed = FOnWindowClosed::CreateSP(this, &SMemTagTreeView::ColorPickerClosed);
			PickerArgs.InitialColor = EditableColorValue;
			PickerArgs.ParentWidget = SharedThis(this);
		}

		OpenColorPicker(PickerArgs);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor SMemTagTreeView::GetEditableColor() const
{
	return EditableColorValue;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::SetEditableColor(FLinearColor NewColor)
{
	EditableColorValue = NewColor;

	const TArray<FTableTreeNodePtr> SelectedNodes = TreeView->GetSelectedItems();
	for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
	{
		if (SelectedNode->Is<FMemTagNode>())
		{
			FMemTagNode& MemTagNode = SelectedNode->As<FMemTagNode>();
			constexpr bool bSetRandomColor = false;
			SetColorToNode(MemTagNode, EditableColorValue, bSetRandomColor);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMemTagTreeView::ColorPickerCancelled(FLinearColor OriginalColor)
{
	SetEditableColor(OriginalColor);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler

#undef LOCTEXT_NAMESPACE
