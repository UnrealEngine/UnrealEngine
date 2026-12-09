// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInputReplayTab.h"

#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IInputDebugSession.h"
#include "Misc/Paths.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerUIStyle.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SInputReplayTab"

static FText FormatReplayElapsed(double Seconds)
{
	FNumberFormattingOptions Options;
	Options.MinimumFractionalDigits = 1;
	Options.MaximumFractionalDigits = 1;
	return FText::AsNumber(Seconds, &Options);
}

void SInputReplayTab::Construct(const FArguments& InArgs)
{
	Extensions = InArgs._Extensions;

	SetCanTick(false);

	// The feed arrives as batched session messages; a coarse poll keeps the
	// list view in sync without ticking the whole widget every frame.
	RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateSP(this, &SInputReplayTab::RefreshEventFeed));

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 8.f, 8.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Header", "Input Recording / Playback"))
			.Font(FAppStyle::GetFontStyle("HeadingExtraSmall"))
		]

		// Why the controls are disabled (connected, but the instance's replay
		// endpoint is not reporting available): a short line plus an info icon
		// whose tooltip carries the runtime fixes (messaging + module).
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 4.f)
		[
			SNew(SHorizontalBox)
			.Visibility_Lambda([this]()
			{
				return (IsConnected() && !IsReplayAvailable()) ? EVisibility::Visible : EVisibility::Collapsed;
			})

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Info"))
				.ToolTipText(LOCTEXT("UnavailableInfoTooltip",
					"The connected instance is not exposing an input-replay endpoint, so record/playback is disabled. Common causes and fixes:\n\n"
					"- UDP messaging not running on the instance: launch it with -PlayerInputDebugger (or -Messaging), or start it at runtime from the instance's console with 'PlayerInputDebugger.StartMessaging', or 'UDPMESSAGING RESTART' on builds without that command (check with 'UDPMESSAGING STATUS'). The persistent option is EnabledByDefault=True under [/Script/UdpMessaging.UdpMessagingSettings] in DefaultEngine.ini.\n"
					"- Older build: the instance predates the PlayerInputDebuggerReplay module - rebuild and redeploy it from current source.\n"
					"- Shipping / headless / dedicated-server process: input replay is not available there by design."))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("UnavailableBanner", "Record/playback unavailable on the connected instance (hover the info icon)."))
				.ColorAndOpacity(FLinearColor(0.95f, 0.6f, 0.2f))
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 4.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage)
				.Image(FPlayerInputDebuggerUIStyle::Get().GetBrush("PlayerInputDebugger.Replay.DelayClock"))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("StartDelayLabel", "Start Delay (s):"))
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(80.f)
				[
					SNew(SSpinBox<float>)
					.MinValue(0.f)
					.MaxValue(300.f)
					.Delta(0.5f)
					.ToolTipText(LOCTEXT("StartDelayTooltip", "Seconds the target waits before recording or playback actually begins, so the game can be set up first. A countdown shows on the target's screen and below."))
					.Value_Lambda([this]() { return StartDelaySeconds; })
					.OnValueChanged_Lambda([this](float NewValue) { StartDelaySeconds = NewValue; })
				]
			]
		]

		// Countdown for a pending (delayed) start on the target.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 4.f)
		[
			SNew(SVerticalBox)
			.Visibility_Lambda([this]()
			{
				return (Session.IsValid() && Session->GetReplayStatus().PendingDelayTotalSeconds > 0.f)
					? EVisibility::Visible : EVisibility::Collapsed;
			})

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text_Lambda([this]() -> FText
				{
					const float Remaining = Session.IsValid() ? Session->GetReplayStatus().PendingDelayRemainingSeconds : 0.f;
					return FText::Format(LOCTEXT("CountdownFmt", "Starting in {0}s..."), FormatReplayElapsed(Remaining));
				})
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 2.f, 0.f, 0.f)
			[
				SNew(SBox)
				.HeightOverride(10.f)
				[
					SNew(SProgressBar)
					.Percent_Lambda([this]() -> TOptional<float>
					{
						if (!Session.IsValid())
						{
							return 0.f;
						}
						const FPlayerInputDebuggerReplayStatusResponse& Status = Session->GetReplayStatus();
						return Status.PendingDelayTotalSeconds > 0.f
							? Status.PendingDelayRemainingSeconds / Status.PendingDelayTotalSeconds
							: 0.f;
					})
				]
			]
		]

		// Countdown until a duration-limited recording stops itself.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 4.f)
		[
			SNew(SVerticalBox)
			.Visibility_Lambda([this]()
			{
				return (Session.IsValid() && Session->GetReplayStatus().AutoStopTotalSeconds > 0.f)
					? EVisibility::Visible : EVisibility::Collapsed;
			})

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text_Lambda([this]() -> FText
				{
					const float Remaining = Session.IsValid() ? Session->GetReplayStatus().AutoStopRemainingSeconds : 0.f;
					return FText::Format(LOCTEXT("AutoStopCountdownFmt", "Recording stops in {0}s..."), FormatReplayElapsed(Remaining));
				})
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 2.f, 0.f, 0.f)
			[
				SNew(SBox)
				.HeightOverride(10.f)
				[
					SNew(SProgressBar)
					.Percent_Lambda([this]() -> TOptional<float>
					{
						if (!Session.IsValid())
						{
							return 0.f;
						}
						const FPlayerInputDebuggerReplayStatusResponse& Status = Session->GetReplayStatus();
						return Status.AutoStopTotalSeconds > 0.f
							? Status.AutoStopRemainingSeconds / Status.AutoStopTotalSeconds
							: 0.f;
					})
				]
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 4.f)
		[
			MakeRecordingSection()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 4.f, 8.f, 4.f)
		[
			MakePlaybackSection()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 4.f, 8.f, 4.f)
		[
			MakeEventFeedSection()
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNullWidget::NullWidget
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 4.f)
		.HAlign(HAlign_Left)
		[
			SNew(SButton)
			.ToolTipText(LOCTEXT("OpenReplayFolderTooltip", "Open this machine's Saved/InputRecordings folder in the OS file browser (same as Input.Replay.OpenFolder). Remote instances keep their recordings on their own disk."))
			.OnClicked(this, &SInputReplayTab::OnOpenRecordingsFolder)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SImage)
					.Image(FPlayerInputDebuggerUIStyle::Get().GetBrush("PlayerInputDebugger.Replay.FolderOpen"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("OpenReplayFolderBtn", "Open Replay Folder"))
				]
			]
		]

		// Status line, polled from the session's periodic replay status responses.
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(FMargin(8.f, 4.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(this, &SInputReplayTab::GetStatusLineText)
					.AutoWrapText(true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					// Last result (often an error): read-only multi-line box so the
					// text can be selected and copied.
					SNew(SMultiLineEditableTextBox)
					.IsReadOnly(true)
					.AllowMultiLine(true)
					.Text_Lambda([this]() -> FText
					{
						return Session.IsValid()
							? FText::Format(LOCTEXT("LastResultFmt", "Last result: {0}"), Session->GetLastReplayResultText())
							: FText::GetEmpty();
					})
					.Visibility_Lambda([this]()
					{
						return (Session.IsValid() && !Session->GetLastReplayResultText().IsEmpty())
							? EVisibility::Visible : EVisibility::Collapsed;
					})
				]
			]
		]
	];
}

SInputReplayTab::~SInputReplayTab()
{
	SetSession(nullptr);
}

void SInputReplayTab::SetSession(TSharedPtr<IInputDebugSession> InSession)
{
	// Everything on this tab reads the session live from per-frame lambdas, so
	// switching sources needs no delegate churn.
	Session = InSession;

	FeedItems.Reset();
	LastSeenFeedVersion = 0;
	if (FeedListView.IsValid())
	{
		FeedListView->RequestListRefresh();
	}
}

TSharedRef<SWidget> SInputReplayTab::MakeEventFeedSection()
{
	return SNew(SExpandableArea)
		.InitiallyCollapsed(false)
		.HeaderPadding(FMargin(4.f, 2.f))
		.HeaderContent()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FeedHeader", "Live Event Feed"))
				.Font(FAppStyle::GetFontStyle("NormalFontBold"))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FeedNote", "streams while recording or playing back; right-click to clear"))
				.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
			]
		]
		.BodyContent()
		[
			SNew(SBox)
			.HeightOverride(220.f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				.Padding(FMargin(4.f, 4.f))
				[
					SAssignNew(FeedListView, SListView<TSharedPtr<FString>>)
					.ListItemsSource(&FeedItems)
					.OnGenerateRow(this, &SInputReplayTab::OnGenerateFeedRow)
					.OnContextMenuOpening(this, &SInputReplayTab::OnFeedContextMenuOpening)
					.SelectionMode(ESelectionMode::Single)
				]
			]
		];
}

TSharedPtr<SWidget> SInputReplayTab::OnFeedContextMenuOpening()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, /*InCommandList*/ nullptr);
	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyFeed", "Copy"),
		LOCTEXT("CopyFeedTooltip", "Copy the selected feed line(s) to the clipboard."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSP(this, &SInputReplayTab::CopySelectedFeedLines),
			FCanExecuteAction::CreateLambda([this]() { return FeedListView.IsValid() && FeedListView->GetNumItemsSelected() > 0; })));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyAllFeed", "Copy All"),
		LOCTEXT("CopyAllFeedTooltip", "Copy the entire feed to the clipboard (e.g. to paste an error log)."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSP(this, &SInputReplayTab::CopyAllFeedLines),
			FCanExecuteAction::CreateLambda([this]() { return FeedItems.Num() > 0; })));
	MenuBuilder.AddMenuSeparator();
	MenuBuilder.AddMenuEntry(
		LOCTEXT("ClearFeed", "Clear"),
		LOCTEXT("ClearFeedTooltip", "Clear the live event feed. The target keeps streaming; new events fill it again."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SInputReplayTab::ClearEventFeed)));
	return MenuBuilder.MakeWidget();
}

void SInputReplayTab::CopySelectedFeedLines()
{
	if (!FeedListView.IsValid())
	{
		return;
	}

	TArray<FString> SelectedLines;
	for (const TSharedPtr<FString>& Item : FeedListView->GetSelectedItems())
	{
		if (Item.IsValid())
		{
			SelectedLines.Add(*Item);
		}
	}

	if (SelectedLines.Num() > 0)
	{
		FPlatformApplicationMisc::ClipboardCopy(*FString::Join(SelectedLines, LINE_TERMINATOR));
	}
}

void SInputReplayTab::CopyAllFeedLines()
{
	TArray<FString> AllLines;
	AllLines.Reserve(FeedItems.Num());
	for (const TSharedPtr<FString>& Item : FeedItems)
	{
		if (Item.IsValid())
		{
			AllLines.Add(*Item);
		}
	}

	if (AllLines.Num() > 0)
	{
		FPlatformApplicationMisc::ClipboardCopy(*FString::Join(AllLines, LINE_TERMINATOR));
	}
}

void SInputReplayTab::ClearEventFeed()
{
	if (Session.IsValid())
	{
		Session->ClearReplayEventFeed();
		LastSeenFeedVersion = Session->GetReplayEventFeedVersion();
	}

	FeedItems.Reset();
	if (FeedListView.IsValid())
	{
		FeedListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SInputReplayTab::OnGenerateFeedRow(TSharedPtr<FString> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FString>>, OwnerTable)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Item.IsValid() ? *Item : FString()))
			.Font(FCoreStyle::GetDefaultFontStyle("Mono", 8))
		];
}

EActiveTimerReturnType SInputReplayTab::RefreshEventFeed(double InCurrentTime, float InDeltaTime)
{
	if (Session.IsValid() && FeedListView.IsValid())
	{
		const uint32 FeedVersion = Session->GetReplayEventFeedVersion();
		if (FeedVersion != LastSeenFeedVersion)
		{
			LastSeenFeedVersion = FeedVersion;
			FeedItems = Session->GetReplayEventFeed();
			FeedListView->RequestListRefresh();
			FeedListView->ScrollToBottom();
		}
	}
	return EActiveTimerReturnType::Continue;
}

TSharedRef<SWidget> SInputReplayTab::MakeRecordingSection()
{
	using namespace UE::PlayerInputDebugger;

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(10.f, 8.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("RecordingHeader", "Recording"))
				.Font(FAppStyle::GetFontStyle("NormalFontBold"))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("RecordHereTooltip", "When checked, the target streams its input to THIS machine, which writes the .jsonl file. Works for any target and is required for consoles whose disk is not writable. When unchecked, the target writes the file to its own disk."))
				.IsChecked_Lambda([this]()
				{
					return bRecordToThisMachine ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.IsEnabled_Lambda([this]()
				{
					// The choice is fixed once a recording (or pending start) exists.
					using namespace UE::PlayerInputDebugger;
					const int32 State = GetReplayState();
					return State != EReplayState::Recording && State != EReplayState::PendingRecord;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					bRecordToThisMachine = (NewState == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("RecordHereLabel", "Write recording on this machine (stream from target)"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("RecordingFileLabel", "File:"))
					.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SAssignNew(RecordingFileInput, SEditableTextBox)
					.HintText(LOCTEXT("RecordingFileHint", "Optional file name; empty generates a timestamped file"))
					.ToolTipText(LOCTEXT("RecordingFileTooltip", "Output file for the recording, written on the connected instance's disk. Bare names go to its Saved/InputRecordings directory; empty generates a timestamped name."))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 4.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("RecordDurationLabel", "Auto-stop (s):"))
					.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(80.f)
					[
						SNew(SSpinBox<float>)
						.MinValue(0.f)
						.MaxValue(3600.f)
						.Delta(1.f)
						.ToolTipText(LOCTEXT("RecordDurationTooltip", "Automatically stop the recording after this many seconds. 0 = record until stopped manually."))
						.Value_Lambda([this]() { return AutoStopDurationSeconds; })
						.OnValueChanged_Lambda([this](float NewValue) { AutoStopDurationSeconds = NewValue; })
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 0.f, 0.f)
				[
					// One transport button: record circle when idle, stop square
					// while recording (or while a delayed recording counts down).
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText_Lambda([this]()
					{
						const int32 State = GetReplayState();
						return (State == EReplayState::Recording || State == EReplayState::PendingRecord)
							? LOCTEXT("StopRecordingTooltip", "Stop the active recording and finalize the file (or cancel a pending delayed start).")
							: LOCTEXT("StartRecordingTooltip", "Start recording all platform input events on the connected instance.");
					})
					.IsEnabled_Lambda([this]()
					{
						return IsReplayAvailable();
					})
					.OnClicked_Lambda([this]() -> FReply
					{
						if (Session.IsValid() && RecordingFileInput.IsValid())
						{
							const int32 State = GetReplayState();
							if (State == EReplayState::Recording || State == EReplayState::PendingRecord)
							{
								Session->StopReplayRecording();
							}
							else if (bRecordToThisMachine)
							{
								Session->StartReplayRecordingToDesktop(RecordingFileInput->GetText().ToString().TrimStartAndEnd(), StartDelaySeconds, AutoStopDurationSeconds);
							}
							else
							{
								Session->StartReplayRecording(RecordingFileInput->GetText().ToString().TrimStartAndEnd(), StartDelaySeconds, AutoStopDurationSeconds);
							}
						}
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image_Lambda([this]()
						{
							const int32 State = GetReplayState();
							return (State == EReplayState::Recording || State == EReplayState::PendingRecord)
								? FPlayerInputDebuggerUIStyle::Get().GetBrush("PlayerInputDebugger.Replay.Stop")
								: FPlayerInputDebuggerUIStyle::Get().GetBrush("PlayerInputDebugger.Replay.Record");
						})
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(this, &SInputReplayTab::GetRecordingStatusText)
				.ColorAndOpacity_Lambda([this]()
				{
					return GetReplayState() == UE::PlayerInputDebugger::EReplayState::Recording
						? FSlateColor(FLinearColor(0.9f, 0.2f, 0.2f))
						: FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f));
				})
				.AutoWrapText(true)
			]
		];
}

TSharedRef<SWidget> SInputReplayTab::MakePlaybackSection()
{
	using namespace UE::PlayerInputDebugger;

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(10.f, 8.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PlaybackHeader", "Playback"))
				.Font(FAppStyle::GetFontStyle("NormalFontBold"))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("PlaybackFileLabel", "File:"))
					.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SAssignNew(PlaybackFileInput, SEditableTextBox)
					.HintText(LOCTEXT("PlaybackFileHint", "Recording file to play"))
					.ToolTipText(LOCTEXT("PlaybackFileTooltip", "Recording file to play back. Use the folder button to pick a file on THIS machine (it is uploaded to the target on Play), or type a path that already exists on the target (bare names resolve against its Saved/InputRecordings)."))
					.OnTextChanged_Lambda([this](const FText&)
					{
						// Manual typing means a target-side path, not a local upload.
						bPlaybackFileIsLocalUpload = false;
					})
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.ToolTipText(LOCTEXT("BrowsePlaybackTooltip", "Browse this machine's disk for a recording (starts in Saved/InputRecordings). When controlling a remote instance, the file must exist on that machine instead."))
					.OnClicked(this, &SInputReplayTab::OnBrowseForPlaybackFile)
					[
						SNew(SHorizontalBox)

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 4.f, 0.f)
						[
							SNew(SImage)
							.Image(FPlayerInputDebuggerUIStyle::Get().GetBrush("PlayerInputDebugger.Replay.FolderOpen"))
						]

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("BrowsePlaybackBtn", "Open playback file"))
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("StartPlaybackTooltip", "Play the recording back on the connected instance. Options come from its Input.Replay.* console variables."))
					.IsEnabled_Lambda([this]()
					{
						const int32 State = GetReplayState();
						return IsReplayAvailable()
							&& State != EReplayState::Playing
							&& State != EReplayState::PendingPlayback
							&& PlaybackFileInput.IsValid()
							&& !PlaybackFileInput->GetText().ToString().TrimStartAndEnd().IsEmpty();
					})
					.OnClicked_Lambda([this]() -> FReply
					{
						if (Session.IsValid() && PlaybackFileInput.IsValid())
						{
							const FString File = PlaybackFileInput->GetText().ToString().TrimStartAndEnd();
							if (bPlaybackFileIsLocalUpload)
							{
								// Stream the local file to the target, which caches and plays it.
								Session->UploadAndPlayReplay(File, StartDelaySeconds);
							}
							else
							{
								Session->StartReplayPlayback(File, StartDelaySeconds);
							}
						}
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image(FPlayerInputDebuggerUIStyle::Get().GetBrush("PlayerInputDebugger.Replay.Play"))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("StopPlaybackTooltip", "Stop the active playback, releasing any held keys/buttons (or cancel a pending delayed start)."))
					.IsEnabled_Lambda([this]()
					{
						const int32 State = GetReplayState();
						return State == EReplayState::Playing || State == EReplayState::PendingPlayback;
					})
					.OnClicked_Lambda([this]() -> FReply
					{
						if (Session.IsValid())
						{
							Session->StopReplayPlayback();
						}
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image(FPlayerInputDebuggerUIStyle::Get().GetBrush("PlayerInputDebugger.Replay.Stop"))
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text_Lambda([this]() -> FText
				{
					return bPlaybackFileIsLocalUpload
						? LOCTEXT("PlaybackUploadNote", "This file is on THIS machine; on Play it is streamed to the connected instance and played from memory (no target-disk write needed).")
						: LOCTEXT("PlaybackPathNote", "This path is resolved on the connected instance's machine. Use the folder button to pick a local file to upload instead.");
				})
				.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
				.AutoWrapText(true)
			]
		];
}

FString SInputReplayTab::GetLocalRecordingsDirectory()
{
	// Mirrors FInputReplayService::GetDefaultRecordingDirectory (the UI module
	// cannot link the runtime replay module): ProjectPersistentDownloadDir so
	// the local path matches where the local process actually writes.
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectPersistentDownloadDir(), TEXT("InputRecordings")));
}

FReply SInputReplayTab::OnBrowseForPlaybackFile()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (DesktopPlatform == nullptr)
	{
		return FReply::Handled();
	}

	const FString DefaultPath = GetLocalRecordingsDirectory();
	IFileManager::Get().MakeDirectory(*DefaultPath, /*Tree*/ true);

	TArray<FString> PickedFiles;
	const bool bPicked = DesktopPlatform->OpenFileDialog(
		FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),
		LOCTEXT("PlaybackFilePickerTitle", "Select an input recording").ToString(),
		DefaultPath,
		FString(),
		TEXT("Input recordings (*.jsonl)|*.jsonl|All files (*.*)|*.*"),
		EFileDialogFlags::None,
		PickedFiles);

	if (bPicked && PickedFiles.Num() > 0 && PlaybackFileInput.IsValid())
	{
		// SetText fires OnTextChanged, which clears the flag; set it after.
		PlaybackFileInput->SetText(FText::FromString(FPaths::ConvertRelativePathToFull(PickedFiles[0])));
		bPlaybackFileIsLocalUpload = true;
	}
	return FReply::Handled();
}

FReply SInputReplayTab::OnOpenRecordingsFolder()
{
	const FString Folder = GetLocalRecordingsDirectory();
	// Create it first so the button works before the first recording.
	IFileManager::Get().MakeDirectory(*Folder, /*Tree*/ true);
	FPlatformProcess::ExploreFolder(*Folder);
	return FReply::Handled();
}

bool SInputReplayTab::IsConnected() const
{
	return Session.IsValid() && Session->GetState() == EInputDebugSessionState::Connected;
}

bool SInputReplayTab::IsReplayAvailable() const
{
	return IsConnected() && Session->GetReplayStatus().bAvailable;
}

int32 SInputReplayTab::GetReplayState() const
{
	return IsReplayAvailable() ? Session->GetReplayStatus().State : UE::PlayerInputDebugger::EReplayState::Idle;
}

FText SInputReplayTab::GetRecordingStatusText() const
{
	using namespace UE::PlayerInputDebugger;

	if (GetReplayState() == EReplayState::PendingRecord)
	{
		return FText::Format(LOCTEXT("RecordingStatusPendingFmt", "Recording starts in {0}s."),
			FormatReplayElapsed(Session->GetReplayStatus().PendingDelayRemainingSeconds));
	}

	if (GetReplayState() != EReplayState::Recording)
	{
		return LOCTEXT("RecordingStatusIdle", "Not recording.");
	}

	const FPlayerInputDebuggerReplayStatusResponse& Status = Session->GetReplayStatus();
	return FText::Format(LOCTEXT("RecordingStatusFmt", "Recording '{0}' - {1} events, {2}s, {3} source."),
		FText::FromString(Status.File),
		FText::AsNumber(Status.EventCount),
		FormatReplayElapsed(Status.ElapsedSeconds),
		Status.bPipelineSource
			? LOCTEXT("RecordingSourcePipeline", "input-thread pipeline")
			: LOCTEXT("RecordingSourceDirect", "direct handler"));
}

FText SInputReplayTab::GetStatusLineText() const
{
	using namespace UE::PlayerInputDebugger;

	if (!Session.IsValid())
	{
		return LOCTEXT("StatusNoSession", "Not connected.");
	}

	if (Session->GetState() != EInputDebugSessionState::Connected)
	{
		return Session->GetStatusText();
	}

	const FPlayerInputDebuggerReplayStatusResponse& Status = Session->GetReplayStatus();
	if (!Status.bAvailable)
	{
		return LOCTEXT("StatusUnavailable", "Input replay is unavailable on the connected instance. It may be an older build without the PlayerInputDebuggerReplay module, a Shipping build, or a headless/server process. Rebuild and redeploy the instance from the current source.");
	}

	switch (Status.State)
	{
	case EReplayState::Recording:
		return FText::Format(LOCTEXT("StatusRecordingFmt", "Recording '{0}' - {1} events, {2}s."),
			FText::FromString(Status.File), FText::AsNumber(Status.EventCount), FormatReplayElapsed(Status.ElapsedSeconds));
	case EReplayState::Playing:
		return FText::Format(LOCTEXT("StatusPlayingFmt", "Playing '{0}' - {1}/{2} events, {3}s."),
			FText::FromString(Status.File), FText::AsNumber(Status.EventsDispatched), FText::AsNumber(Status.EventCount),
			FormatReplayElapsed(Status.ElapsedSeconds));
	case EReplayState::PendingRecord:
		return FText::Format(LOCTEXT("StatusPendingRecordFmt", "Recording '{0}' starts in {1}s."),
			FText::FromString(Status.File), FormatReplayElapsed(Status.PendingDelayRemainingSeconds));
	case EReplayState::PendingPlayback:
		return FText::Format(LOCTEXT("StatusPendingPlaybackFmt", "Playback of '{0}' starts in {1}s."),
			FText::FromString(Status.File), FormatReplayElapsed(Status.PendingDelayRemainingSeconds));
	default:
		return LOCTEXT("StatusIdle", "Idle.");
	}
}

#undef LOCTEXT_NAMESPACE
