// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularTestRunTabs.h"

#if WITH_MODULAR_TEST_RUNNER

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "InputCoreTypes.h"
#include "ModularTestLiveStatus.h"
#include "ModularTestLog.h"
#include "ModularTestRunnerStyle.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "TestItems.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

#define LOCTEXT_NAMESPACE "ModularTestRunTabs"

namespace ModularTestRunTabs::Private
{
	// A hundred-pass soak streams past any readable history, and every append walks the visible rows again.
	constexpr int32 RunLogNodeCap = 20000;
	constexpr int32 RunLogEvictionChunk = 2000;
	constexpr int32 RunLogEntriesPerGroupCap = 256;

	constexpr int32 RowErrorExcerptMaxChars = 120;

	EModularTestRunLogKind ClassifyCompletion(EAutomationState Status, bool bHasWarnings)
	{
		if (Status == EAutomationState::Fail)
		{
			return EModularTestRunLogKind::Fail;
		}

		if (bHasWarnings)
		{
			return EModularTestRunLogKind::Warn;
		}

		return Status == EAutomationState::Skipped ? EModularTestRunLogKind::Skip : EModularTestRunLogKind::Pass;
	}

	EAutomationState MapOutcomeToStatus(EModularTestPhaseOutcome Outcome)
	{
		switch (Outcome)
		{
		case EModularTestPhaseOutcome::Completed: return EAutomationState::Success;
		case EModularTestPhaseOutcome::Failed: return EAutomationState::Fail;
		case EModularTestPhaseOutcome::TimedOut: return EAutomationState::Fail;
		default: return EAutomationState::Skipped;
		}
	}

	FSlateColor MapOutcomeToColor(EModularTestPhaseOutcome Outcome)
	{
		switch (Outcome)
		{
		case EModularTestPhaseOutcome::Completed: return FStyleColors::AccentGreen;
		case EModularTestPhaseOutcome::Failed: return FStyleColors::Error;
		case EModularTestPhaseOutcome::TimedOut: return FStyleColors::Error;
		case EModularTestPhaseOutcome::Cancelled: return FStyleColors::Warning;
		default: return FSlateColor::UseSubduedForeground();
		}
	}

	FText BuildRunTabHeaderText(const FModularTestRunTabConfig& Config)
	{
		const FText CheckedText = FText::FormatOrdered(LOCTEXT("RunTabCheckedTests", "{0} {0}|plural(one=test,other=tests)"), Config.CheckedTestCount);
		const FText BackendText = FText::FromString(LexToString(Config.Backend));

		if (Config.RunCount == 1)
		{
			return FText::FormatOrdered(LOCTEXT("RunTabHeader", "{0} - {1}"), CheckedText, BackendText);
		}

		return FText::FormatOrdered(LOCTEXT("RunTabHeaderWithPasses", "{0}, {1} {1}|plural(one=pass,other=passes) - {2}"), CheckedText, Config.RunCount, BackendText);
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

void SModularTestRunTabs::AddRunTab(const FModularTestRunTabConfig& Config, const ModularTestRunnerUICore::FRunManifest& Manifest)
{
	// A predecessor whose run never reported cannot freeze itself, so the arrival of a new run is what retires it.
	FreezeLiveTab();

	const FRunTabEntryRef Entry = MakeShared<FRunTabEntry>();
	Entry->Config = Config;
	Entry->Manifest = Manifest;

	// The ordinal always advances so the scopeless fallback stays unique across scoped neighbors.
	const FString ScopeLabel = ModularTestRunnerUICore::ComputeRunScopeLabel(Entry->Manifest);
	const int32 RunOrdinal = NextRunOrdinal++;
	Entry->Label = ScopeLabel.IsEmpty() ? FString::Printf(TEXT("Run %d"), RunOrdinal) : ScopeLabel;

	Entry->HeaderText = ModularTestRunTabs::Private::BuildRunTabHeaderText(Config);
	Entry->LiveStartSeconds = FPlatformTime::Seconds();

	for (const ModularTestRunnerUICore::FRunManifestRow& Row : Entry->Manifest.Rows)
	{
		if (Row.Dispatch == ModularTestRunnerUICore::ERunManifestDispatch::Dispatched)
		{
			Entry->DispatchedKeys.Add(Row.BroadcastKey);
			Entry->ManifestPlugins.Add(Row.PluginName);
		}
	}

	BuildManifestTreeItems(Entry);

	RunTabEntries.Add(Entry);
	ContentSwitcher->AddSlot()
	[
		BuildRunTabPanel(Entry)
	];

	ContentSwitcher->SetActiveWidgetIndex(RunTabEntries.Num());

	RebuildTabStrip();
}

void SModularTestRunTabs::BuildManifestTreeItems(const FRunTabEntryRef& Entry)
{
	TSet<FString> SeenPlugins;
	for (const ModularTestRunnerUICore::FRunManifestRow& Row : Entry->Manifest.Rows)
	{
		SeenPlugins.Add(Row.PluginName);
	}

	TMap<FString, TSharedPtr<FManifestTreeItem>> GroupsByKey;
	for (int32 RowIndex = 0; RowIndex < Entry->Manifest.Rows.Num(); ++RowIndex)
	{
		const ModularTestRunnerUICore::FRunManifestRow& Row = Entry->Manifest.Rows[RowIndex];

		const FString GroupKey = Row.PluginName + TEXT("/") + Row.SuiteDisplayName;
		TSharedPtr<FManifestTreeItem>& Group = GroupsByKey.FindOrAdd(GroupKey);
		if (!Group.IsValid())
		{
			Group = MakeShared<FManifestTreeItem>();
			Group->GroupLabel = SeenPlugins.Num() > 1 ? Row.PluginName + TEXT(" - ") + Row.SuiteDisplayName : Row.SuiteDisplayName;
			Entry->ManifestTreeRoots.Add(Group);
		}

		const TSharedPtr<FManifestTreeItem> Child = MakeShared<FManifestTreeItem>();
		Child->RowIndex = RowIndex;
		Group->Children.Add(Child);

		// The live status names tests by their raw registered path; lifecycle spotlights key on suite names instead.
		if (Row.Kind == ModularTestRunnerUICore::ERunManifestRowKind::Test && Row.Dispatch == ModularTestRunnerUICore::ERunManifestDispatch::Dispatched)
		{
			Entry->TreeItemsByRegisteredPath.Add(Row.RegisteredPath, Child);
		}
	}

	// The manifest carries no order claim, so only the lifecycle edges are pinned: setup first, teardown last.
	for (const TSharedPtr<FManifestTreeItem>& Group : Entry->ManifestTreeRoots)
	{
		const TArray<ModularTestRunnerUICore::FRunManifestRow>& Rows = Entry->Manifest.Rows;

		Group->Children.StableSort([&Rows](const TSharedPtr<FManifestTreeItem>& Left, const TSharedPtr<FManifestTreeItem>& Right)
		{
			const auto KindRank = [&Rows](const TSharedPtr<FManifestTreeItem>& Item) -> int32
			{
				switch (Rows[Item->RowIndex].Kind)
				{
				case ModularTestRunnerUICore::ERunManifestRowKind::SuiteSetup:
					return 0;
				case ModularTestRunnerUICore::ERunManifestRowKind::Test:
					return 1;
				case ModularTestRunnerUICore::ERunManifestRowKind::SuiteTeardown:
					return 2;
				}

				return 1;
			};

			return KindRank(Left) < KindRank(Right);
		});
	}
}

TSharedRef<SWidget> SModularTestRunTabs::BuildManifestTree(const FRunTabEntryRef& Entry)
{
	const TSharedRef<STreeView<TSharedPtr<FManifestTreeItem>>> ManifestTree = SNew(STreeView<TSharedPtr<FManifestTreeItem>>)
		.TreeItemsSource(&Entry->ManifestTreeRoots)
		.OnGenerateRow(this, &SModularTestRunTabs::OnGenerateManifestRow, Entry)
		.OnGetChildren(this, &SModularTestRunTabs::OnGetManifestChildren)
		.OnSelectionChanged(this, &SModularTestRunTabs::OnManifestSelectionChanged, Entry)
		.SelectionMode(ESelectionMode::Single);

	for (const TSharedPtr<FManifestTreeItem>& Group : Entry->ManifestTreeRoots)
	{
		ManifestTree->SetItemExpansion(Group, true);
	}

	Entry->ManifestTreeView = ManifestTree;

	return SNew(SBorder)
	.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
	.Padding(4.f)
	[
		ManifestTree
	];
}

TSharedRef<ITableRow> SModularTestRunTabs::OnGenerateManifestRow(TSharedPtr<FManifestTreeItem> Item, const TSharedRef<STableViewBase>& OwnerTable, FRunTabEntryRef Entry)
{
	if (!Item.IsValid() || !Entry->Manifest.Rows.IsValidIndex(Item->RowIndex))
	{
		return SNew(STableRow<TSharedPtr<FManifestTreeItem>>, OwnerTable)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Item.IsValid() ? Item->GroupLabel : FString()))
			.Font(FModularTestRunnerStyle::Get().GetFontStyle("ModularTestRunner.Section"))
		];
	}

	const ModularTestRunnerUICore::FRunManifestRow& Row = Entry->Manifest.Rows[Item->RowIndex];
	const FString BroadcastKey = Row.BroadcastKey;
	const bool bDispatched = Row.Dispatch == ModularTestRunnerUICore::ERunManifestDispatch::Dispatched;

	const TSharedRef<SHorizontalBox> RowBox = SNew(SHorizontalBox);

	RowBox->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(4.f, 0.f, 4.f, 0.f)
	[
		SNew(SImage)
		.Image_Lambda([Entry, BroadcastKey]()
		{
			const FModularTestRunRowState* RowState = Entry->RowStates.Find(BroadcastKey);

			EAutomationState DisplayStatus = EAutomationState::NotRun;
			if (RowState)
			{
				DisplayStatus = RowState->LatestStatus == EAutomationState::InProcess ? EAutomationState::InProcess : RowState->MergedStatus;
			}

			return ModularTestRunnerUICore::GetTestStatusBrush(DisplayStatus);
		})
	];

	RowBox->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(FText::FromString(Row.DisplayName))
		.ColorAndOpacity(bDispatched ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground())
	];

	if (!bDispatched)
	{
		RowBox->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(8.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(FString::Printf(TEXT("(%ls)"), *ModularTestRunnerUICore::DescribeManifestRowExclusion(Row.Dispatch))))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	}

	RowBox->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(8.f, 0.f, 0.f, 0.f)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("RowWarnBadge", "warn"))
		.ColorAndOpacity(FStyleColors::Warning)
		.Visibility_Lambda([Entry, BroadcastKey]()
		{
			const FModularTestRunRowState* RowState = Entry->RowStates.Find(BroadcastKey);

			return RowState && RowState->bHasWarnings ? EVisibility::Visible : EVisibility::Collapsed;
		})
	];

	RowBox->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(8.f, 0.f, 0.f, 0.f)
	[
		SNew(STextBlock)
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.Text_Lambda([Entry, BroadcastKey]()
		{
			const FModularTestRunRowState* RowState = Entry->RowStates.Find(BroadcastKey);

			if (!RowState || RowState->CompletionCount == 0)
			{
				return FText::GetEmpty();
			}

			return FText::FromString(FString::Printf(TEXT("%.2fs"), RowState->DurationSeconds));
		})
	];

	// Spotlight predicates reproduce the executor's suite-phase rules; a hand-rolled path compare would light the wrong row mid-swap.
	const FString RegisteredPath = Row.RegisteredPath;
	const FString SuiteDisplayName = Row.SuiteDisplayName;
	const FString RowDisplayName = Row.DisplayName;
	const bool bLifecycleRow = Row.Kind != ModularTestRunnerUICore::ERunManifestRowKind::Test;

	const TAttribute<EVisibility> SpotlightVisibility = TAttribute<EVisibility>::CreateLambda([Entry, RegisteredPath, SuiteDisplayName, RowDisplayName, bLifecycleRow]()
	{
		if (!Entry->bIsLive)
		{
			return EVisibility::Collapsed;
		}

		bool bLiveRow = false;
		if (bLifecycleRow)
		{
			bLiveRow = ModularTestRunnerUICore::IsLiveSuiteRow(Entry->LiveSnapshot, SuiteDisplayName) && Entry->LiveSnapshot.PhaseDisplayName == RowDisplayName;
		}
		else
		{
			bLiveRow = ModularTestRunnerUICore::IsLiveTestRow(Entry->LiveSnapshot, RegisteredPath);
		}

		return bLiveRow ? EVisibility::Visible : EVisibility::Collapsed;
	});

	RowBox->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(8.f, 0.f, 0.f, 0.f)
	[
		SNew(SThrobber)
		.Visibility(SpotlightVisibility)
	];

	RowBox->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(4.f, 0.f, 0.f, 0.f)
	[
		SNew(STextBlock)
		.Visibility(SpotlightVisibility)
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.Text_Lambda([Entry]() { return FText::FromString(ModularTestRunnerUICore::FormatLiveRowElapsed(Entry->LiveSnapshot.PhaseDisplayName, Entry->LiveSnapshot.PhaseStartSeconds, FPlatformTime::Seconds())); })
	];

	RowBox->AddSlot()
	.FillWidth(1.f)
	.VAlign(VAlign_Center)
	.Padding(8.f, 0.f, 0.f, 0.f)
	[
		SNew(STextBlock)
		.ColorAndOpacity(FStyleColors::Error)
		.Text_Lambda([Entry, BroadcastKey]()
		{
			const FModularTestRunRowState* RowState = Entry->RowStates.Find(BroadcastKey);

			if (!RowState || RowState->MergedStatus != EAutomationState::Fail)
			{
				return FText::GetEmpty();
			}

			return FText::FromString(ModularTestRunnerUICore::MakeFirstErrorExcerpt(RowState->Entries, ModularTestRunTabs::Private::RowErrorExcerptMaxChars));
		})
	];

	return SNew(STableRow<TSharedPtr<FManifestTreeItem>>, OwnerTable)
	[
		RowBox
	];
}

void SModularTestRunTabs::OnGetManifestChildren(TSharedPtr<FManifestTreeItem> Item, TArray<TSharedPtr<FManifestTreeItem>>& OutChildren) const
{
	if (Item.IsValid())
	{
		OutChildren = Item->Children;
	}
}

void SModularTestRunTabs::RoutePhaseEvent(const FModularTestPhaseEvent& Event)
{
	const TSharedPtr<FRunTabEntry> LiveEntry = FindLiveEntry();
	if (!LiveEntry.IsValid())
	{
		return;
	}

	// Run boundaries name no plugin; a named plugin outside the manifest is another run's phase.
	// A foreign run's boundaries name no plugin either, so they pass this gate until the live channels carry a run identity.
	if (!Event.PluginName.IsEmpty() && !LiveEntry->ManifestPlugins.Contains(Event.PluginName))
	{
		return;
	}

	// The spotlight and the header already name the live phase, and phase starts are not guaranteed a completion to pair with.
	if (Event.Type != EModularTestPhaseEventType::PhaseStarted)
	{
		// Outcome defaults to Completed on every event, so only a completion may be read for severity.
		const bool bCompletion = Event.Type == EModularTestPhaseEventType::PhaseCompleted || Event.Type == EModularTestPhaseEventType::RunCompleted;
		const bool bLoudOutcome = bCompletion && (Event.Outcome == EModularTestPhaseOutcome::Failed || Event.Outcome == EModularTestPhaseOutcome::TimedOut);

		const TSharedPtr<FModularTestRunLogNode> Node = MakeShared<FModularTestRunLogNode>();
		Node->TimeStamp = FDateTime::Now().ToString(TEXT("%H:%M:%S"));
		Node->Severity = bLoudOutcome ? EAutomationEventType::Error : EAutomationEventType::Info;
		Node->Kind = Event.Type == EModularTestPhaseEventType::Milestone ? EModularTestRunLogKind::Milestone : EModularTestRunLogKind::Phase;
		Node->Text = ModularTestRunnerUICore::FormatPhaseEventBody(Event);

		// Lifecycle rows scope the log by their key; their phase and milestone rows carry it to survive that filter.
		if (!Event.PluginName.IsEmpty() && !Event.SuiteDisplayName.IsEmpty() && (Event.PhaseDisplayName == TEXT("SuiteSetup") || Event.PhaseDisplayName == TEXT("SuiteTeardown")))
		{
			Node->BroadcastKey = ModularTestRunnerUICore::MakeBroadcastKey(FString::Printf(TEXT("ModularTest.%ls.%ls.%ls"), *Event.PluginName, *Event.SuiteDisplayName, *Event.PhaseDisplayName));
		}

		AppendLogNode(LiveEntry.ToSharedRef(), Node);
	}

	// The close-all boundary can outrun the status poll, so the freeze and the executor's own numbers stamp here.
	if (Event.Type == EModularTestPhaseEventType::RunCompleted)
	{
		LiveEntry->TerminalOutcome = Event.Outcome;
		LiveEntry->TerminalDurationSeconds = Event.DurationSeconds;
		LiveEntry->bHasTerminalOutcome = true;

		FreezeLiveTab();
	}
}

TSharedRef<SWidget> SModularTestRunTabs::BuildRunLog(const FRunTabEntryRef& Entry)
{
	const TSharedRef<STreeView<TSharedPtr<FModularTestRunLogNode>>> LogTree = SNew(STreeView<TSharedPtr<FModularTestRunLogNode>>)
		.TreeItemsSource(&Entry->FilteredLogNodes)
		.OnGenerateRow(this, &SModularTestRunTabs::OnGenerateLogRow)
		.OnGetChildren(this, &SModularTestRunTabs::OnGetLogChildren)
		.SelectionMode(ESelectionMode::Multi)
		.OnContextMenuOpening(FOnContextMenuOpening::CreateSP(this, &SModularTestRunTabs::OnLogContextMenuOpening, Entry))
		.OnKeyDownHandler(FOnKeyDown::CreateSP(this, &SModularTestRunTabs::OnLogKeyDown, Entry));

	Entry->LogTreeView = LogTree;

	const auto MakeKindToggle = [this, Entry](EModularTestRunLogKind Kind, const FText& Label) -> TSharedRef<SWidget>
	{
		return SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked_Lambda([Entry, Kind]()
			{
				return IsLogKindShown(*Entry, Kind) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged(this, &SModularTestRunTabs::OnLogKindToggled, Entry, Kind)
			[
				SNew(STextBlock)
				.Text_Lambda([Entry, Kind, Label]()
				{
					return FText::FormatOrdered(LOCTEXT("RunLogKindToggle", "{0} ({1})"), Label, GetLogKindCount(*Entry, Kind));
				})
			];
	};

	return SNew(SVerticalBox)

	+ SVerticalBox::Slot()
	.AutoHeight()
	.Padding(0.f, 0.f, 0.f, 4.f)
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			MakeKindToggle(EModularTestRunLogKind::Fail, LOCTEXT("RunLogFailures", "Failures"))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.f, 0.f, 0.f, 0.f)
		[
			MakeKindToggle(EModularTestRunLogKind::Skip, LOCTEXT("RunLogSkips", "Skips"))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.f, 0.f, 0.f, 0.f)
		[
			MakeKindToggle(EModularTestRunLogKind::Pass, LOCTEXT("RunLogPasses", "Passes"))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.f, 0.f, 0.f, 0.f)
		[
			MakeKindToggle(EModularTestRunLogKind::Phase, LOCTEXT("RunLogPhases", "Phases"))
		]
	]

	+ SVerticalBox::Slot()
	.FillHeight(1.f)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			LogTree
		]
	];
}

TSharedRef<ITableRow> SModularTestRunTabs::OnGenerateLogRow(TSharedPtr<FModularTestRunLogNode> Node, const TSharedRef<STableViewBase>& OwnerTable)
{
	FSlateColor Color = FSlateColor::UseForeground();
	if (Node->Severity == EAutomationEventType::Error)
	{
		Color = FStyleColors::Error;
	}
	else if (Node->Severity == EAutomationEventType::Warning)
	{
		Color = FStyleColors::Warning;
	}

	return SNew(STableRow<TSharedPtr<FModularTestRunLogNode>>, OwnerTable)
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 8.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Node->TimeStamp))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Node->Text))
			.ColorAndOpacity(Color)
		]
	];
}

void SModularTestRunTabs::OnGetLogChildren(TSharedPtr<FModularTestRunLogNode> Node, TArray<TSharedPtr<FModularTestRunLogNode>>& OutChildren) const
{
	if (!Node.IsValid())
	{
		return;
	}

	// A group's own kind decides whether it shows; its entries are the reason it was opened, so they are never filtered.
	OutChildren = Node->Children;
}

void SModularTestRunTabs::OnLogKindToggled(ECheckBoxState NewState, FRunTabEntryRef Entry, EModularTestRunLogKind Kind)
{
	const bool bShow = NewState == ECheckBoxState::Checked;

	switch (Kind)
	{
	case EModularTestRunLogKind::Fail:
		Entry->bShowFailures = bShow;
		break;
	case EModularTestRunLogKind::Skip:
		Entry->bShowSkips = bShow;
		break;
	case EModularTestRunLogKind::Pass:
		Entry->bShowPasses = bShow;
		break;
	default:
		Entry->bShowPhases = bShow;
		break;
	}

	RefreshFilteredLogNodes(Entry);
}

void SModularTestRunTabs::AccumulateLogKind(const FRunTabEntryRef& Entry, EModularTestRunLogKind Kind, int32 Delta)
{
	switch (Kind)
	{
	case EModularTestRunLogKind::Fail:
		Entry->LogFailCount += Delta;
		break;
	case EModularTestRunLogKind::Skip:
		Entry->LogSkipCount += Delta;
		break;
	case EModularTestRunLogKind::Pass:
		Entry->LogPassCount += Delta;
		break;
	case EModularTestRunLogKind::Warn:
		Entry->LogWarnCount += Delta;
		break;
	default:
		Entry->LogPhaseCount += Delta;
		break;
	}
}

int32 SModularTestRunTabs::GetLogKindCount(const FRunTabEntry& Entry, EModularTestRunLogKind Kind)
{
	switch (Kind)
	{
	case EModularTestRunLogKind::Fail: return Entry.LogFailCount;
	case EModularTestRunLogKind::Skip: return Entry.LogSkipCount;
	case EModularTestRunLogKind::Pass: return Entry.LogPassCount;
	case EModularTestRunLogKind::Warn: return Entry.LogWarnCount;
	default: return Entry.LogPhaseCount;
	}
}

bool SModularTestRunTabs::IsLogKindShown(const FRunTabEntry& Entry, EModularTestRunLogKind Kind)
{
	switch (Kind)
	{
	case EModularTestRunLogKind::Fail: return Entry.bShowFailures;
	case EModularTestRunLogKind::Skip: return Entry.bShowSkips;
	case EModularTestRunLogKind::Pass: return Entry.bShowPasses;

	// A warning on a passing test is the one result the tree cannot spell out, so it has no toggle to hide behind.
	case EModularTestRunLogKind::Warn: return true;
	default: return Entry.bShowPhases;
	}
}

FReply SModularTestRunTabs::OnLogKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent, FRunTabEntryRef Entry) const
{
	if (KeyEvent.GetKey() == EKeys::C && KeyEvent.IsControlDown())
	{
		CopySelectedLogRows(Entry);

		return FReply::Handled();
	}

	return FReply::Unhandled();
}

TSharedPtr<SWidget> SModularTestRunTabs::OnLogContextMenuOpening(FRunTabEntryRef Entry) const
{
	const TSharedPtr<STreeView<TSharedPtr<FModularTestRunLogNode>>> LogTree = Entry->LogTreeView.Pin();

	// An empty widget still opens as a menu; only an invalid pointer tells the view there is no menu to show.
	if (!LogTree.IsValid() || LogTree->GetNumItemsSelected() <= 0)
	{
		return nullptr;
	}

	FMenuBuilder MenuBuilder(/*bShouldCloseAfterMenuSelection*/ true, nullptr);

	MenuBuilder.BeginSection("ModularTestRunTabsLogContextMenu", LOCTEXT("RunLogContextMenuHeading", "Run log"));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyRunLog", "Copy"),
		LOCTEXT("CopyRunLogTooltip", "Copy the selected run log lines to the clipboard."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SModularTestRunTabs::CopySelectedLogRows, Entry)));
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void SModularTestRunTabs::CopySelectedLogRows(FRunTabEntryRef Entry) const
{
	const FString SelectedText = BuildSelectedLogText(Entry);

	if (!SelectedText.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*SelectedText);
	}
}

FString SModularTestRunTabs::BuildSelectedLogText(const FRunTabEntryRef& Entry) const
{
	const TSharedPtr<STreeView<TSharedPtr<FModularTestRunLogNode>>> LogTree = Entry->LogTreeView.Pin();
	if (!LogTree.IsValid())
	{
		return FString();
	}

	FString SelectedText;

	// Walk the filtered stream, not GetSelectedItems, so copied lines keep on-screen order rather than selection order.
	const auto AppendIfSelected = [&SelectedText, &LogTree](const TSharedPtr<FModularTestRunLogNode>& Node)
	{
		if (!LogTree->IsItemSelected(Node))
		{
			return;
		}

		if (!SelectedText.IsEmpty())
		{
			SelectedText += LINE_TERMINATOR;
		}

		SelectedText += FString::Printf(TEXT("%ls  %ls"), *Node->TimeStamp, *Node->Text);
	};

	for (const TSharedPtr<FModularTestRunLogNode>& Node : Entry->FilteredLogNodes)
	{
		AppendIfSelected(Node);

		for (const TSharedPtr<FModularTestRunLogNode>& Child : Node->Children)
		{
			AppendIfSelected(Child);
		}
	}

	return SelectedText;
}

// Test rows only: a suite lifecycle outcome surfaces on its own row and in the run's outcome badge, never in these counts.
FModularTestRunTabTally SModularTestRunTabs::ComputeRunTabTally(const FRunTabEntry& Entry)
{
	FModularTestRunTabTally Tally;

	for (const ModularTestRunnerUICore::FRunManifestRow& Row : Entry.Manifest.Rows)
	{
		if (Row.Kind != ModularTestRunnerUICore::ERunManifestRowKind::Test)
		{
			continue;
		}

		if (Row.Dispatch != ModularTestRunnerUICore::ERunManifestDispatch::Dispatched)
		{
			++Tally.Excluded;
			continue;
		}

		const FModularTestRunRowState* RowState = Entry.RowStates.Find(Row.BroadcastKey);
		if (!RowState || RowState->CompletionCount == 0)
		{
			++Tally.NotRun;
			continue;
		}

		if (RowState->MergedStatus == EAutomationState::Fail)
		{
			++Tally.Failed;
		}
		else if (RowState->MergedStatus == EAutomationState::Skipped)
		{
			++Tally.Skipped;
		}
		else if (RowState->bHasWarnings)
		{
			++Tally.Warned;
		}
		else
		{
			++Tally.Passed;
		}
	}

	return Tally;
}

const FModularTestRunTabTally& SModularTestRunTabs::ResolveRunTabTally(const FRunTabEntryRef& Entry)
{
	if (Entry->bTallyDirty)
	{
		Entry->CachedTally = ComputeRunTabTally(*Entry);
		Entry->bTallyDirty = false;
	}

	return Entry->CachedTally;
}

void SModularTestRunTabs::SetLogScope(const FRunTabEntryRef& Entry, const FString& BroadcastKey)
{
	Entry->LogScopeKey = BroadcastKey;

	RefreshFilteredLogNodes(Entry);
}

void SModularTestRunTabs::AppendLogNode(const FRunTabEntryRef& Entry, const TSharedPtr<FModularTestRunLogNode>& Node)
{
	Entry->LogNodes.Add(Node);

	AccumulateLogKind(Entry, Node->Kind, 1);

	if (DoesLogNodePass(*Entry, *Node))
	{
		Entry->FilteredLogNodes.Add(Node);
	}

	const TSharedPtr<STreeView<TSharedPtr<FModularTestRunLogNode>>> LogTree = Entry->LogTreeView.Pin();
	if (LogTree.IsValid())
	{
		// Tail the stream while the user is at the end; never yank them off history they scrolled up to read.
		const bool bWasAtEnd = LogTree->GetScrollDistanceRemaining().Y <= UE_KINDA_SMALL_NUMBER;

		LogTree->RequestTreeRefresh();

		if (Node->bDefaultExpanded)
		{
			LogTree->SetItemExpansion(Node, true);
		}

		if (bWasAtEnd)
		{
			LogTree->ScrollToBottom();
		}
	}

	Entry->LogNodeBudgetCount += 1 + Node->Children.Num();

	EvictExcessLogNodes(Entry, ModularTestRunTabs::Private::RunLogNodeCap, ModularTestRunTabs::Private::RunLogEvictionChunk);
}

void SModularTestRunTabs::EvictExcessLogNodes(const FRunTabEntryRef& Entry, int32 MaxNodes, int32 EvictionChunk)
{
	// The chunk is hysteresis so the front shift stays off every append; the budget counts entry children, not just groups.
	if (Entry->LogNodeBudgetCount <= MaxNodes + EvictionChunk)
	{
		return;
	}

	int32 RemoveCount = 0;
	while (RemoveCount < Entry->LogNodes.Num() && Entry->LogNodeBudgetCount > MaxNodes)
	{
		const TSharedPtr<FModularTestRunLogNode>& Evicted = Entry->LogNodes[RemoveCount];

		AccumulateLogKind(Entry, Evicted->Kind, -1);
		Entry->LogNodeBudgetCount -= 1 + Evicted->Children.Num();
		++RemoveCount;
	}

	Entry->LogNodes.RemoveAt(0, RemoveCount);

	RefreshFilteredLogNodes(Entry);
}

void SModularTestRunTabs::RefreshFilteredLogNodes(const FRunTabEntryRef& Entry)
{
	Entry->FilteredLogNodes.Reset();

	for (const TSharedPtr<FModularTestRunLogNode>& Node : Entry->LogNodes)
	{
		if (Node.IsValid() && DoesLogNodePass(*Entry, *Node))
		{
			Entry->FilteredLogNodes.Add(Node);
		}
	}

	const TSharedPtr<STreeView<TSharedPtr<FModularTestRunLogNode>>> LogTree = Entry->LogTreeView.Pin();
	if (LogTree.IsValid())
	{
		LogTree->RequestTreeRefresh();
	}
}

bool SModularTestRunTabs::DoesLogNodePass(const FRunTabEntry& Entry, const FModularTestRunLogNode& Node)
{
	if (!Entry.LogScopeKey.IsEmpty() && Node.BroadcastKey != Entry.LogScopeKey)
	{
		return false;
	}

	return IsLogKindShown(Entry, Node.Kind);
}

void SModularTestRunTabs::OnManifestSelectionChanged(TSharedPtr<FManifestTreeItem> Item, ESelectInfo::Type SelectInfo, FRunTabEntryRef Entry)
{
	if (!Item.IsValid() || !Entry->Manifest.Rows.IsValidIndex(Item->RowIndex))
	{
		SetLogScope(Entry, FString());

		return;
	}

	const ModularTestRunnerUICore::FRunManifestRow& Row = Entry->Manifest.Rows[Item->RowIndex];

	SetLogScope(Entry, Row.Dispatch == ModularTestRunnerUICore::ERunManifestDispatch::Dispatched ? Row.BroadcastKey : FString());
}

void SModularTestRunTabs::RouteTestState(const ModularTestRunnerUICore::FRunTestState& State)
{
	// Foreign automation runs fire the same hooks; only the live tab's own dispatched keys may land.
	const TSharedPtr<FRunTabEntry> LiveEntry = FindLiveEntry();
	if (!LiveEntry.IsValid())
	{
		// A frozen tab is immutable, so a completion that arrives after its freeze has nowhere to render and only the log can report it.
		if (RunTabEntries.ContainsByPredicate([&State](const FRunTabEntryRef& Entry) { return Entry->DispatchedKeys.Contains(State.BroadcastKey); }))
		{
			UE_LOGF(LogModularTest, Log, "Run tab dropped a completion for %ls: the tab that dispatched it had already frozen.", *State.BroadcastKey);
		}

		return;
	}

	if (!LiveEntry->DispatchedKeys.Contains(State.BroadcastKey))
	{
		return;
	}

	FModularTestRunRowState& RowState = LiveEntry->RowStates.FindOrAdd(State.BroadcastKey);
	RowState.LatestStatus = State.Status;

	if (State.Status == EAutomationState::InProcess)
	{
		return;
	}

	RowState.MergedStatus = ModularTestRunnerUICore::MergeTestStatus(RowState.MergedStatus, State.Status);
	RowState.bHasWarnings |= State.bHasWarnings;
	RowState.DurationSeconds = State.DurationSeconds;
	++RowState.CompletionCount;
	LiveEntry->bTallyDirty = true;

	// Only a loud pass has entries worth reading, and a later clean pass must not take them away.
	if (State.Status == EAutomationState::Fail || State.bHasWarnings)
	{
		RowState.Entries = State.Entries;
	}

	const ModularTestRunnerUICore::FRunManifestRow* ManifestRow = LiveEntry->Manifest.Rows.FindByPredicate([&State](const ModularTestRunnerUICore::FRunManifestRow& Row) { return Row.BroadcastKey == State.BroadcastKey && Row.Dispatch == ModularTestRunnerUICore::ERunManifestDispatch::Dispatched; });
	const FString RowDisplayName = ManifestRow ? ManifestRow->DisplayName : State.BroadcastKey;

	const TCHAR* StatusLabel = TEXT("Success");
	if (State.Status == EAutomationState::Fail)
	{
		StatusLabel = TEXT("Fail");
	}
	else if (State.Status == EAutomationState::Skipped)
	{
		StatusLabel = TEXT("Skipped");
	}

	const TSharedPtr<FModularTestRunLogNode> GroupNode = MakeShared<FModularTestRunLogNode>();
	GroupNode->TimeStamp = FDateTime::Now().ToString(TEXT("%H:%M:%S"));
	GroupNode->Severity = State.Status == EAutomationState::Fail ? EAutomationEventType::Error : (State.bHasWarnings ? EAutomationEventType::Warning : EAutomationEventType::Info);
	GroupNode->Kind = ModularTestRunTabs::Private::ClassifyCompletion(State.Status, State.bHasWarnings);
	GroupNode->Text = FString::Printf(TEXT("%ls: %ls (%.2fs)"), *RowDisplayName, StatusLabel, State.DurationSeconds);
	GroupNode->BroadcastKey = State.BroadcastKey;

	// Failures open so their entries read at a glance; passes fold to keep the stream scannable.
	GroupNode->bDefaultExpanded = State.Status == EAutomationState::Fail;

	// One chatty completion cannot own the whole ring; the tail row says what was cut.
	const int32 ChildEntryCount = FMath::Min(State.Entries.Num(), ModularTestRunTabs::Private::RunLogEntriesPerGroupCap);
	for (int32 EntryIndex = 0; EntryIndex < ChildEntryCount; ++EntryIndex)
	{
		const FTestLogMessage& EntryMessage = State.Entries[EntryIndex];

		const TSharedPtr<FModularTestRunLogNode> ChildNode = MakeShared<FModularTestRunLogNode>();
		ChildNode->TimeStamp = GroupNode->TimeStamp;
		ChildNode->Severity = EntryMessage.Type;
		ChildNode->Kind = GroupNode->Kind;
		ChildNode->Text = EntryMessage.Text;
		ChildNode->BroadcastKey = State.BroadcastKey;
		GroupNode->Children.Add(ChildNode);
	}

	if (State.Entries.Num() > ChildEntryCount)
	{
		const TSharedPtr<FModularTestRunLogNode> OverflowNode = MakeShared<FModularTestRunLogNode>();
		OverflowNode->TimeStamp = GroupNode->TimeStamp;
		OverflowNode->Kind = GroupNode->Kind;
		OverflowNode->Text = FString::Printf(TEXT("%d more entries"), State.Entries.Num() - ChildEntryCount);
		OverflowNode->BroadcastKey = State.BroadcastKey;
		GroupNode->Children.Add(OverflowNode);
	}

	AppendLogNode(LiveEntry.ToSharedRef(), GroupNode);
}

void SModularTestRunTabs::UpdateLiveProgress(const FModularTestLiveStatus& Snapshot)
{
	// A run this window never started has no live entry, so its progress is dropped rather than misrouted.
	const TSharedPtr<FRunTabEntry> LiveEntry = FindLiveEntry();
	if (!LiveEntry.IsValid())
	{
		return;
	}

	// A Session Frontend or command-line run drives this same channel, and its run clock is the only thing that tells it apart.
	if (LiveEntry->bAdoptedRunStart && Snapshot.RunStartSeconds != LiveEntry->LiveStartSeconds)
	{
		return;
	}

	LiveEntry->CompletedTests = Snapshot.CompletedTests;
	LiveEntry->TotalTests = Snapshot.TotalTests;
	LiveEntry->PhaseDisplayName = Snapshot.PhaseDisplayName;
	LiveEntry->bHasSeenRunningSnapshot = true;

	// The run clock predates the accept when a dispatch lags; adopt it once so elapsed reads the run, not the tab.
	if (!LiveEntry->bAdoptedRunStart && Snapshot.RunStartSeconds > 0.0)
	{
		LiveEntry->LiveStartSeconds = Snapshot.RunStartSeconds;
		LiveEntry->bAdoptedRunStart = true;
	}

	const bool bCurrentTestChanged = LiveEntry->LiveSnapshot.CurrentTestPath != Snapshot.CurrentTestPath;
	LiveEntry->LiveSnapshot = Snapshot;

	if (bCurrentTestChanged)
	{
		const TSharedPtr<STreeView<TSharedPtr<FManifestTreeItem>>> ManifestTree = LiveEntry->ManifestTreeView.Pin();
		const TSharedPtr<FManifestTreeItem> LiveItem = LiveEntry->TreeItemsByRegisteredPath.FindRef(Snapshot.CurrentTestPath);

		if (ManifestTree.IsValid() && LiveItem.IsValid())
		{
			ManifestTree->RequestScrollIntoView(LiveItem);
		}
	}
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
	// A zero count carries no news, so it reads subdued; the remainder chips have nothing to say at zero and go away.
	const auto MakeTallyChip = [Entry](const FText& Label, const FSlateColor& LoudColor, const TFunction<int32(const FModularTestRunTabTally&)>& SelectCount, bool bHideWhenZero) -> TSharedRef<SWidget>
	{
		return SNew(STextBlock)
			.Text_Lambda([Entry, Label, SelectCount]()
			{
				return FText::FormatOrdered(LOCTEXT("RunTabTallyChip", "{0} {1}"), SelectCount(ResolveRunTabTally(Entry)), Label);
			})
			.ColorAndOpacity_Lambda([Entry, LoudColor, SelectCount]() -> FSlateColor
			{
				return SelectCount(ResolveRunTabTally(Entry)) > 0 ? LoudColor : FSlateColor::UseSubduedForeground();
			})
			.Visibility_Lambda([Entry, SelectCount, bHideWhenZero]()
			{
				return bHideWhenZero && SelectCount(ResolveRunTabTally(Entry)) == 0 ? EVisibility::Collapsed : EVisibility::Visible;
			});
	};

	return SNew(SBorder)
	.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
	.Padding(8.f)
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Entry->HeaderText)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(this, &SModularTestRunTabs::GetRunTabOutcomeText, Entry)
				.ColorAndOpacity(this, &SModularTestRunTabs::GetRunTabOutcomeColor, Entry)
				.Visibility(this, &SModularTestRunTabs::GetRunTabOutcomeVisibility, Entry)
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 2.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				MakeTallyChip(LOCTEXT("RunTabChipPassed", "passed"), FStyleColors::AccentGreen, [](const FModularTestRunTabTally& Tally) { return Tally.Passed; }, /*bHideWhenZero*/ false)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				MakeTallyChip(LOCTEXT("RunTabChipWarn", "warn"), FStyleColors::Warning, [](const FModularTestRunTabTally& Tally) { return Tally.Warned; }, /*bHideWhenZero*/ false)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				MakeTallyChip(LOCTEXT("RunTabChipFailed", "failed"), FStyleColors::Error, [](const FModularTestRunTabTally& Tally) { return Tally.Failed; }, /*bHideWhenZero*/ false)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				MakeTallyChip(LOCTEXT("RunTabChipSkipped", "skipped"), FSlateColor::UseSubduedForeground(), [](const FModularTestRunTabTally& Tally) { return Tally.Skipped; }, /*bHideWhenZero*/ false)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				MakeTallyChip(LOCTEXT("RunTabChipNotRun", "not run"), FStyleColors::Warning, [](const FModularTestRunTabTally& Tally) { return Tally.NotRun; }, /*bHideWhenZero*/ true)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				MakeTallyChip(LOCTEXT("RunTabChipExcluded", "excluded"), FSlateColor::UseSubduedForeground(), [](const FModularTestRunTabTally& Tally) { return Tally.Excluded; }, /*bHideWhenZero*/ true)
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 2.f)
		[
			SNew(STextBlock)
			.Text(this, &SModularTestRunTabs::GetRunTabProgressText, Entry)
			.Visibility(this, &SModularTestRunTabs::GetRunTabProgressVisibility, Entry)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 2.f)
		[
			SNew(STextBlock)
			.Text(this, &SModularTestRunTabs::GetRunTabElapsedText, Entry)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(STextBlock)
			.Text_Lambda([Entry]() { return FText::FromString(Entry->LiveSnapshot.DetailText); })
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
			.Visibility_Lambda([Entry]() { return Entry->bIsLive && !Entry->LiveSnapshot.DetailText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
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
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)

			+ SSplitter::Slot()
			.Value(0.45f)
			[
				BuildManifestTree(Entry)
			]

			+ SSplitter::Slot()
			.Value(0.55f)
			[
				BuildRunLog(Entry)
			]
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
				.Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SImage)
					.Visibility_Lambda([Entry]() { return Entry->bIsLive ? EVisibility::Collapsed : EVisibility::Visible; })
					.Image(this, &SModularTestRunTabs::GetRunTabOutcomeBrush, Entry)
				]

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
	// The line tracks a run in flight; a finished run reads from the outcome badge, the chips and the tree.
	if (!Entry->bIsLive)
	{
		return FText::GetEmpty();
	}

	if (Entry->TotalTests <= 0)
	{
		return LOCTEXT("RunTabWaiting", "Waiting for the run to start...");
	}

	const FText CountsText = FText::FromString(ModularTestRunnerUICore::FormatRunTabProgress(Entry->CompletedTests, Entry->TotalTests, Entry->Config.RunCount));

	if (Entry->PhaseDisplayName.IsEmpty())
	{
		return CountsText;
	}

	return FText::FormatOrdered(LOCTEXT("RunTabCountsWithPhase", "{0} - {1}"), CountsText, FText::FromString(Entry->PhaseDisplayName));
}

EVisibility SModularTestRunTabs::GetRunTabProgressVisibility(FRunTabEntryRef Entry) const
{
	return Entry->bIsLive ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SModularTestRunTabs::GetRunTabElapsedText(FRunTabEntryRef Entry) const
{
	if (!Entry->bIsLive)
	{
		// The executor times the run itself; the tab's own clock only stands in for a run that never reported a completion.
		const double FinalSeconds = Entry->bHasTerminalOutcome ? Entry->TerminalDurationSeconds : Entry->FrozenElapsedSeconds;

		return FText::FormatOrdered(LOCTEXT("RunTabTook", "Took {0}s"), FMath::RoundToInt32(FinalSeconds));
	}

	return FText::FormatOrdered(LOCTEXT("RunTabElapsed", "Elapsed: {0}s"), FMath::RoundToInt32(FPlatformTime::Seconds() - Entry->LiveStartSeconds));
}

FText SModularTestRunTabs::GetRunTabOutcomeText(FRunTabEntryRef Entry) const
{
	if (!Entry->bHasTerminalOutcome)
	{
		return FText::GetEmpty();
	}

	return FText::FromString(ModularTestRunnerUICore::DescribeRunOutcome(Entry->TerminalOutcome));
}

FSlateColor SModularTestRunTabs::GetRunTabOutcomeColor(FRunTabEntryRef Entry) const
{
	return ModularTestRunTabs::Private::MapOutcomeToColor(Entry->TerminalOutcome);
}

EVisibility SModularTestRunTabs::GetRunTabOutcomeVisibility(FRunTabEntryRef Entry) const
{
	return Entry->bHasTerminalOutcome ? EVisibility::Visible : EVisibility::Collapsed;
}

const FSlateBrush* SModularTestRunTabs::GetRunTabOutcomeBrush(FRunTabEntryRef Entry) const
{
	// A run that never reported its outcome still froze, so the rows it did collect stand in for one.
	if (Entry->bHasTerminalOutcome)
	{
		return ModularTestRunnerUICore::GetTestStatusBrush(ModularTestRunTabs::Private::MapOutcomeToStatus(Entry->TerminalOutcome));
	}

	const FModularTestRunTabTally& Tally = ResolveRunTabTally(Entry);

	EAutomationState Outcome = EAutomationState::NotRun;
	if (Tally.Failed > 0)
	{
		Outcome = EAutomationState::Fail;
	}
	else if (Tally.Passed + Tally.Warned + Tally.Skipped > 0)
	{
		Outcome = EAutomationState::Success;
	}

	return ModularTestRunnerUICore::GetTestStatusBrush(Outcome);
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
