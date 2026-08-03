// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularTestRunTabs.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestLiveStatus.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ModularTestRunTabs"

namespace ModularTestRunTabs::Private
{
	FText BuildRunTabHeaderText(const FModularTestRunTabConfig& Config)
	{
		const FText CheckedText = FText::FormatOrdered(LOCTEXT("RunTabCheckedTests", "{0} {0}|plural(one=test,other=tests)"), Config.CheckedTestCount);
		const FText BackendText = FText::FromString(LexToString(Config.Backend));
		const FText StartedText = FText::FromString(Config.StartedAt.ToString(TEXT("%H:%M:%S")));

		if (Config.RunCount == 1)
		{
			return FText::FormatOrdered(LOCTEXT("RunTabHeader", "{0} - {1} - started {2}"), CheckedText, BackendText, StartedText);
		}

		return FText::FormatOrdered(LOCTEXT("RunTabHeaderWithPasses", "{0}, {1} {1}|plural(one=pass,other=passes) - {2} - started {3}"), CheckedText, Config.RunCount, BackendText, StartedText);
	}
}

void SModularTestRunTabs::Construct(const FArguments& InArgs)
{
	OnStopRunRequested = InArgs._OnStopRunRequested;

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 4.f, 4.f, 0.f)
		[
			SAssignNew(TabStrip, SHorizontalBox)
			.Visibility(this, &SModularTestRunTabs::GetTabStripVisibility)
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(ContentSwitcher, SWidgetSwitcher)

			+ SWidgetSwitcher::Slot()
			[
				InArgs._TestsContent.Widget
			]
		]
	];

	RebuildTabStrip();
}

void SModularTestRunTabs::AddRunTab(const FModularTestRunTabConfig& Config)
{
	// The framework runs one suite at a time, so a still-live predecessor freezes before its successor arrives.
	FreezeLiveTab();

	const FRunTabEntryRef Entry = MakeShared<FRunTabEntry>();
	Entry->Config = Config;
	Entry->Label = FString::Printf(TEXT("Run %d"), NextRunOrdinal++);
	Entry->HeaderText = ModularTestRunTabs::Private::BuildRunTabHeaderText(Config);
	Entry->LiveStartSeconds = FPlatformTime::Seconds();

	RunTabEntries.Add(Entry);
	ContentSwitcher->AddSlot()
	[
		BuildRunTabPanel(Entry)
	];

	ContentSwitcher->SetActiveWidgetIndex(RunTabEntries.Num());

	RebuildTabStrip();
}

void SModularTestRunTabs::UpdateLiveProgress(const FModularTestLiveStatus& Snapshot)
{
	// A run this window never started has no live entry, so its progress is dropped rather than misrouted.
	const TSharedPtr<FRunTabEntry> LiveEntry = FindLiveEntry();
	if (!LiveEntry.IsValid())
	{
		return;
	}

	LiveEntry->CompletedTests = Snapshot.CompletedTests;
	LiveEntry->TotalTests = Snapshot.TotalTests;
	LiveEntry->PhaseDisplayName = Snapshot.PhaseDisplayName;
	LiveEntry->bHasSeenRunningSnapshot = true;
}

bool SModularTestRunTabs::HasLiveTabSeenRun() const
{
	const TSharedPtr<FRunTabEntry> LiveEntry = FindLiveEntry();

	return LiveEntry.IsValid() && LiveEntry->bHasSeenRunningSnapshot;
}

void SModularTestRunTabs::FreezeLiveTab()
{
	const TSharedPtr<FRunTabEntry> LiveEntry = FindLiveEntry();
	if (!LiveEntry.IsValid())
	{
		return;
	}

	LiveEntry->FrozenElapsedSeconds = FPlatformTime::Seconds() - LiveEntry->LiveStartSeconds;
	LiveEntry->bIsLive = false;
}

TSharedPtr<SModularTestRunTabs::FRunTabEntry> SModularTestRunTabs::FindLiveEntry() const
{
	for (const FRunTabEntryRef& Entry : RunTabEntries)
	{
		if (Entry->bIsLive)
		{
			return Entry;
		}
	}

	return nullptr;
}

void SModularTestRunTabs::SelectTestsTab()
{
	ContentSwitcher->SetActiveWidgetIndex(0);
}

void SModularTestRunTabs::SelectRunTab(const FRunTabEntryRef& Entry)
{
	const int32 EntryIndex = RunTabEntries.IndexOfByKey(Entry);

	if (EntryIndex != INDEX_NONE)
	{
		ContentSwitcher->SetActiveWidgetIndex(EntryIndex + 1);
	}
}

bool SModularTestRunTabs::CanCloseRunTab(FRunTabEntryRef Entry) const
{
	// A dispatch the runner refuses async never reports and never clears the run flag, so a tab that has not reported stays disposable by hand.
	return !Entry->bIsLive || !Entry->bHasSeenRunningSnapshot;
}

void SModularTestRunTabs::CloseRunTab(FRunTabEntryRef Entry)
{
	if (!CanCloseRunTab(Entry))
	{
		return;
	}

	const int32 EntryIndex = RunTabEntries.IndexOfByKey(Entry);

	if (EntryIndex == INDEX_NONE)
	{
		return;
	}

	const int32 ActiveIndex = ContentSwitcher->GetActiveWidgetIndex();
	const int32 ClosedSwitcherIndex = EntryIndex + 1;

	const TSharedPtr<SWidget> PanelWidget = ContentSwitcher->GetWidget(ClosedSwitcherIndex);
	if (PanelWidget.IsValid())
	{
		ContentSwitcher->RemoveSlot(PanelWidget.ToSharedRef());
	}

	RunTabEntries.RemoveAt(EntryIndex);

	// Assigned explicitly rather than trusting RemoveSlot's own index shift; the closed-tab case prefers Tests over the engine's previous-slot fallback.
	if (ActiveIndex == ClosedSwitcherIndex)
	{
		ContentSwitcher->SetActiveWidgetIndex(0);
	}
	else if (ActiveIndex > ClosedSwitcherIndex)
	{
		ContentSwitcher->SetActiveWidgetIndex(ActiveIndex - 1);
	}

	RebuildTabStrip();
}

TSharedRef<SWidget> SModularTestRunTabs::BuildRunTabPanel(const FRunTabEntryRef& Entry)
{
	return SNew(SBorder)
	.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
	.Padding(8.f)
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			SNew(STextBlock)
			.Text(Entry->HeaderText)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 2.f)
		[
			SNew(STextBlock)
			.Text(this, &SModularTestRunTabs::GetRunTabProgressText, Entry)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(STextBlock)
			.Text(this, &SModularTestRunTabs::GetRunTabElapsedText, Entry)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("StopRunButton", "Stop"))
				.ToolTipText(LOCTEXT("StopRunTooltip", "Stop this run"))
				.Visibility(this, &SModularTestRunTabs::GetStopButtonVisibility, Entry)
				.OnClicked(this, &SModularTestRunTabs::OnStopClicked)
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SSpacer)
		]
	];
}

void SModularTestRunTabs::RebuildTabStrip()
{
	TabStrip->ClearChildren();

	TabStrip->AddSlot()
	.AutoWidth()
	[
		SNew(SCheckBox)
		.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
		.ToolTipText(LOCTEXT("TestsTabTooltip", "Browse and select tests"))
		.IsChecked(this, &SModularTestRunTabs::GetTestsTabCheckState)
		.OnCheckStateChanged(this, &SModularTestRunTabs::OnTestsTabSelected)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("TestsTabLabel", "Tests"))
		]
	];

	for (const FRunTabEntryRef& Entry : RunTabEntries)
	{
		TabStrip->AddSlot()
		.AutoWidth()
		.Padding(2.f, 0.f, 0.f, 0.f)
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked(this, &SModularTestRunTabs::GetRunTabCheckState, Entry)
			.OnCheckStateChanged(this, &SModularTestRunTabs::OnRunTabSelected, Entry)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Entry->Label))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("CloseRunTabTooltip", "Close this run tab. A run that is reporting progress cannot be closed until it finishes."))
					.IsEnabled(this, &SModularTestRunTabs::CanCloseRunTab, Entry)
					.OnClicked(this, &SModularTestRunTabs::OnCloseTabClicked, Entry)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.X"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
		];
	}
}

EVisibility SModularTestRunTabs::GetTabStripVisibility() const
{
	return RunTabEntries.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

ECheckBoxState SModularTestRunTabs::GetTestsTabCheckState() const
{
	return ContentSwitcher->GetActiveWidgetIndex() == 0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SModularTestRunTabs::OnTestsTabSelected(ECheckBoxState)
{
	SelectTestsTab();
}

ECheckBoxState SModularTestRunTabs::GetRunTabCheckState(FRunTabEntryRef Entry) const
{
	const int32 EntryIndex = RunTabEntries.IndexOfByKey(Entry);

	return EntryIndex != INDEX_NONE && ContentSwitcher->GetActiveWidgetIndex() == EntryIndex + 1 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SModularTestRunTabs::OnRunTabSelected(ECheckBoxState, FRunTabEntryRef Entry)
{
	SelectRunTab(Entry);
}

FReply SModularTestRunTabs::OnCloseTabClicked(FRunTabEntryRef Entry)
{
	CloseRunTab(Entry);

	return FReply::Handled();
}

FText SModularTestRunTabs::GetRunTabProgressText(FRunTabEntryRef Entry) const
{
	if (Entry->TotalTests <= 0)
	{
		return Entry->bIsLive ? LOCTEXT("RunTabWaiting", "Waiting for the run to start...") : LOCTEXT("RunTabNoProgress", "No progress was reported.");
	}

	const FText CountsText = FText::FormatOrdered(LOCTEXT("RunTabCounts", "{0} / {1} tests"), Entry->CompletedTests, Entry->TotalTests);

	if (!Entry->bIsLive)
	{
		return FText::FormatOrdered(LOCTEXT("RunTabCountsFinished", "{0} - finished"), CountsText);
	}

	if (Entry->PhaseDisplayName.IsEmpty())
	{
		return CountsText;
	}

	return FText::FormatOrdered(LOCTEXT("RunTabCountsWithPhase", "{0} - {1}"), CountsText, FText::FromString(Entry->PhaseDisplayName));
}

FText SModularTestRunTabs::GetRunTabElapsedText(FRunTabEntryRef Entry) const
{
	const double ElapsedSeconds = Entry->bIsLive ? FPlatformTime::Seconds() - Entry->LiveStartSeconds : Entry->FrozenElapsedSeconds;

	return FText::FormatOrdered(LOCTEXT("RunTabElapsed", "Elapsed: {0}s"), FMath::RoundToInt32(ElapsedSeconds));
}

EVisibility SModularTestRunTabs::GetStopButtonVisibility(FRunTabEntryRef Entry) const
{
	return Entry->bIsLive ? EVisibility::Visible : EVisibility::Collapsed;
}

FReply SModularTestRunTabs::OnStopClicked()
{
	OnStopRunRequested.ExecuteIfBound();

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_MODULAR_TEST_RUNNER
