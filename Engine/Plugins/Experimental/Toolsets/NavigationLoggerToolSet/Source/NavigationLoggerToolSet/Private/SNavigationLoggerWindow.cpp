// Copyright Epic Games, Inc. All Rights Reserved.
#include "SNavigationLoggerWindow.h"
#include "NavLogQuery.h"
#include "NavLogTypes.h"
#include "NavLogUI.h"
#include "SNavLogRow.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Commands/UIAction.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Misc/ConfigCacheIni.h"
#include "Debugging/SlateDebugging.h"
#include "PropertyEditorModule.h"
#include "IStructureDetailsView.h"
#include "DetailsViewArgs.h"
#include "Modules/ModuleManager.h"
#include "UObject/StructOnScope.h"
#include "NavLogWidgetRefCustomization.h"
#include "IDetailsView.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Styling/CoreStyle.h"

#if WITH_SLATE_DEBUGGING
#include "SlateNavigationRecorder.h"
#include "NavLogSymbolication.h"
#endif

#define LOCTEXT_NAMESPACE "SNavigationLoggerWindow"

void SNavigationLoggerWindow::Construct(const FArguments& InArgs)
{
	EnabledTypes = NavLogTypes::DefaultEnabledEventTypes();

	// Load persisted sort + hidden-column config before building the header.
	LoadColumnConfig();

	// Build the multi-column header. CanSelectGeneratedColumn(true) enables the right-click
	// header menu to toggle columns; OnHiddenColumnsListChanged persists the user's choice.
	SAssignNew(HeaderRow, SHeaderRow)
		.CanSelectGeneratedColumn(true)
		.OnHiddenColumnsListChanged(FSimpleDelegate::CreateSP(this, &SNavigationLoggerWindow::OnHiddenColumnsChanged));

	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Status)
		.DefaultLabel(FText::GetEmpty())
		.FixedWidth(18.0f));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Seq)
		.DefaultLabel(LOCTEXT("ColSeq", "Seq"))
		.ManualWidth(60.0f)
		.SortMode(this, &SNavigationLoggerWindow::GetSortModeForColumn, NavLogCol::Seq)
		.OnSort(this, &SNavigationLoggerWindow::OnColumnSort));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Time)
		.DefaultLabel(LOCTEXT("ColTime", "Time"))
		.ManualWidth(70.0f)
		.SortMode(this, &SNavigationLoggerWindow::GetSortModeForColumn, NavLogCol::Time)
		.OnSort(this, &SNavigationLoggerWindow::OnColumnSort));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Type)
		.DefaultLabel(LOCTEXT("ColType", "Type"))
		.ManualWidth(130.0f)
		.SortMode(this, &SNavigationLoggerWindow::GetSortModeForColumn, NavLogCol::Type)
		.OnSort(this, &SNavigationLoggerWindow::OnColumnSort));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Cause)
		.DefaultLabel(LOCTEXT("ColCause", "Cause/Dir"))
		.ManualWidth(120.0f));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Key)
		.DefaultLabel(LOCTEXT("ColKey", "Key"))
		.ManualWidth(90.0f));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::User)
		.DefaultLabel(LOCTEXT("ColUser", "User"))
		.ManualWidth(50.0f)
		.SortMode(this, &SNavigationLoggerWindow::GetSortModeForColumn, NavLogCol::User)
		.OnSort(this, &SNavigationLoggerWindow::OnColumnSort));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Target)
		.DefaultLabel(LOCTEXT("ColTarget", "Target"))
		.FillWidth(1.0f));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Frame)
		.DefaultLabel(LOCTEXT("ColFrame", "Frame"))
		.ManualWidth(70.0f));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::From)
		.DefaultLabel(LOCTEXT("ColFrom", "From"))
		.ManualWidth(120.0f));
	HeaderRow->AddColumn(
		SHeaderRow::Column(NavLogCol::Intent)
		.DefaultLabel(LOCTEXT("ColIntent", "Intent"))
		.ManualWidth(50.0f));

	// Apply the hidden-column set after the columns exist. LoadColumnConfig already seeds the
	// default {Frame,From,Intent} when NO config key exists; once the user has customized columns,
	// an empty set legitimately means "hide nothing" and must stay empty (don't re-default here).
	for (const FName& Id : HiddenColumnsCfg)
	{
		HeaderRow->SetShowGeneratedColumn(Id, false);
	}

	{
		FPropertyEditorModule& PE = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		FDetailsViewArgs DVArgs;
		DVArgs.bAllowSearch = true;
		DVArgs.bHideSelectionTip = true;
		DVArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		// FNavLogRecord's fields are UPROPERTY(BlueprintReadOnly) with no Edit/Visible specifier, so
		// they lack CPF_Edit and the property editor filters them all out by default (empty panel).
		// Force visibility so the reflected record actually renders. (Read-only in practice: the
		// FStructOnScope is a throwaway copy re-populated on every selection change.)
		DVArgs.bForceHiddenPropertyVisibility = true;
		FStructureDetailsViewArgs SVArgs;
		DetailsView = PE.CreateStructureDetailView(DVArgs, SVArgs, nullptr, LOCTEXT("EventStruct", "Event"));

		if (IDetailsView* DV = DetailsView->GetDetailsView())
		{
			DV->RegisterInstancedCustomPropertyTypeLayout(
				"NavLogWidgetRef",
				FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FNavLogWidgetRefCustomization::MakeInstance));

			// Hide the two array fields; they are rendered in dedicated readable sections below the grid.
			DV->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda(
				[](const FPropertyAndParent& PP)
				{
					auto IsHidden = [](const FName N){ return N == FName("Callstack") || N == FName("NewWidgetPath"); };
					if (IsHidden(PP.Property.GetFName())) { return false; }
					for (const FProperty* Par : PP.ParentProperties)
					{
						if (Par && IsHidden(Par->GetFName())) { return false; }
					}
					return true;
				}));
		}
	}

	ChildSlot
	[
		SNew(SVerticalBox)

		// --- Toolbar (Task 3): record toggle, clear, search, filter, options, status ---
		+ SVerticalBox::Slot().AutoHeight().Padding(2)
		[ BuildToolbar() ]

		// --- Body: list | detail ---
		+ SVerticalBox::Slot().FillHeight(1.0f).Padding(4)
		[
			SNew(SSplitter)
			+ SSplitter::Slot().Value(0.62f)
			[
				SAssignNew(ListView, SListView<FEntryPtr>)
				.ListItemsSource(&VisibleEntries)
				.OnGenerateRow(this, &SNavigationLoggerWindow::OnGenerateRow)
				.OnSelectionChanged(this, &SNavigationLoggerWindow::OnSelectionChanged)
				.SelectionMode(ESelectionMode::Single)
				.HeaderRow(HeaderRow.ToSharedRef())
			]
			+ SSplitter::Slot().Value(0.38f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					DetailsView->GetWidget().ToSharedRef()
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(2.0f)
				[
					SNew(SExpandableArea)
					.InitiallyCollapsed(false)
					.AreaTitle(LOCTEXT("WidgetPathTitle", "Widget path (root -> leaf)"))
					.BodyContent()
					[
						SNew(SBox).MaxDesiredHeight(140.0f)
						[
							SNew(SMultiLineEditableTextBox)
							.IsReadOnly(true)
							.AllowMultiLine(true)
							.AutoWrapText(true)
							.Text(this, &SNavigationLoggerWindow::GetWidgetPathText)
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(2.0f)
				[
					SNew(SExpandableArea)
					.InitiallyCollapsed(false)
					.AreaTitle(LOCTEXT("CallstackTitle", "Callstack"))
					.BodyContent()
					[
						SNew(SBox).MaxDesiredHeight(220.0f)
						[
							SNew(SMultiLineEditableTextBox)
							.IsReadOnly(true)
							.AllowMultiLine(true)
							.AutoWrapText(true)
							.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
							.Text(this, &SNavigationLoggerWindow::GetCallstackText)
						]
					]
				]
			]
		]
	];

	// Live auto-refresh ~0.3s.
	RegisterActiveTimer(0.3f, FWidgetActiveTimerDelegate::CreateSP(this, &SNavigationLoggerWindow::TickRefresh));

#if WITH_SLATE_DEBUGGING
	FSlateNavigationRecorder::Get().SetOwnWindowRoot(AsShared());
#endif
}

SNavigationLoggerWindow::~SNavigationLoggerWindow()
{
#if WITH_SLATE_DEBUGGING
	// Only relinquish the shared recorder's own-window root if we are still the registered owner.
	// A reopened tab may have already re-registered itself; clearing unconditionally would disable
	// the live window's self-event-filtering.
	FSlateNavigationRecorder::Get().ClearOwnWindowRootIf(this);
#endif
}

EActiveTimerReturnType SNavigationLoggerWindow::TickRefresh(double, float)
{
	PullNewEntries();
	return EActiveTimerReturnType::Continue;
}

void SNavigationLoggerWindow::PullNewEntries()
{
#if WITH_SLATE_DEBUGGING
	// Cap on how many rows the window retains, so a long session can't grow unbounded even as
	// the recorder's ring buffer evicts. Oldest window rows are trimmed first.
	static const int32 MaxWindowRows = 8192;

	FSlateNavigationRecorder& Rec = FSlateNavigationRecorder::Get();

	// Cheap O(1) probe: the next seq to be assigned. It climbs as events arrive and resets to 0
	// when recording is (re)started or the log is cleared — including from the MCP tools, not
	// just this window's buttons. That reset is what keeps the shared-recorder workflow honest.
	const int64 NextSeq = Rec.GetNextSeq();

	// Buffer was reset out from under us (NextSeq went backwards): drop our accumulation and
	// re-sync from scratch so the table doesn't freeze showing now-evicted rows.
	if (NextSeq < LastNextSeq)
	{
		AllEntries.Reset();
		VisibleEntries.Reset();
		bHasSelected = false;
		LastSeenSeq = -1;
		BaseTimeSeconds = 0.0;   // re-anchor the relative Time column to the next session's first event
		if (ListView.IsValid()) { ListView->RequestListRefresh(); }
	}

	// Nothing new since last tick — no-op (keeps idle/hidden ticks cheap: no full-buffer copy).
	if (NextSeq == LastNextSeq)
	{
		return;
	}
	LastNextSeq = NextSeq;

	TArray<FNavLogRecord> All;
	Rec.GetRecordsNewestFirst(All);
	TArray<FNavLogTimelineEntry> Timeline = NavLogQuery::BuildTimeline(All, TEXT(""), TEXT(""), -1, 0); // 0 = all (no type/cause filter)
	bool bAdded = false;
	for (const FNavLogTimelineEntry& E : Timeline)
	{
		if (E.Seq > LastSeenSeq)
		{
			AllEntries.Add(MakeShared<FNavLogTimelineEntry>(E));
			LastSeenSeq = E.Seq;
			bAdded = true;
		}
	}
	if (AllEntries.Num() > MaxWindowRows)
	{
		AllEntries.RemoveAt(0, AllEntries.Num() - MaxWindowRows);
	}
	// Anchor relative Time column to the first retained entry's timestamp.
	if (BaseTimeSeconds == 0.0 && AllEntries.Num() > 0 && AllEntries[0].IsValid())
	{
		BaseTimeSeconds = AllEntries[0]->TimeSeconds;
	}
	if (bAdded) { RebuildVisible(); }
#endif
}

bool SNavigationLoggerWindow::PassesFilter(const FNavLogTimelineEntry& E) const
{
	const int32 V = (int32)E.EventType;
	if (EnabledTypes.IsValidIndex(V) && !EnabledTypes[V]) { return false; }
	if (FilterUser >= 0 && E.UserIndex != FilterUser) { return false; }
	if (!SearchLower.IsEmpty())
	{
		if (!E.FromLeaf.ToLower().Contains(SearchLower) && !E.ToLeaf.ToLower().Contains(SearchLower))
		{ return false; }
	}
	return true;
}

void SNavigationLoggerWindow::RebuildVisible()
{
	VisibleEntries.Reset();
	for (const FEntryPtr& E : AllEntries)
	{
		if (E.IsValid() && PassesFilter(*E)) { VisibleEntries.Add(E); }
	}
	NavLogUI::SortEntries(VisibleEntries, SortColumn, bSortAscending);
	if (ListView.IsValid()) { ListView->RequestListRefresh(); }
}

TSharedRef<ITableRow> SNavigationLoggerWindow::OnGenerateRow(FEntryPtr Item, const TSharedRef<STableViewBase>& Owner)
{
	return SNew(SNavLogRow, Owner).Entry(Item).BaseTimeSeconds(BaseTimeSeconds);
}

void SNavigationLoggerWindow::OnSelectionChanged(FEntryPtr Item, ESelectInfo::Type)
{
	bHasSelected = false;
#if WITH_SLATE_DEBUGGING
	if (Item.IsValid() && FSlateNavigationRecorder::Get().TryGetRecordBySeq(Item->Seq, SelectedRecord))
	{
		NavLogSymbolication::SymbolicateInPlace(SelectedRecord);
		bHasSelected = true;
		DetailStruct = MakeShared<FStructOnScope>(FNavLogRecord::StaticStruct());
		FNavLogRecord::StaticStruct()->CopyScriptStruct(DetailStruct->GetStructMemory(), &SelectedRecord);
		if (DetailsView.IsValid()) { DetailsView->SetStructureData(DetailStruct); }
	}
	else if (DetailsView.IsValid())
	{
		DetailStruct.Reset();
		DetailsView->SetStructureData(nullptr);
	}
#else
	if (DetailsView.IsValid()) { DetailsView->SetStructureData(nullptr); }
#endif
}

FText SNavigationLoggerWindow::GetStatusText() const
{
#if WITH_SLATE_DEBUGGING
	const FNavLogStatus S = FSlateNavigationRecorder::Get().GetStatus();
	return FText::FromString(FString::Printf(TEXT("Rec: %s   count: %d   dropped: %d"),
		S.bRecording ? TEXT("ON") : TEXT("off"), S.RecordCount, S.DroppedCount));
#else
	return LOCTEXT("Unavailable", "SlateNav unavailable (WITH_SLATE_DEBUGGING off)");
#endif
}

FText SNavigationLoggerWindow::GetWidgetPathText() const
{
	if (!bHasSelected) { return LOCTEXT("NoSelPath", "(select an event)"); }
	return FText::FromString(NavLogUI::FormatWidgetPath(SelectedRecord.NewWidgetPath));
}

FText SNavigationLoggerWindow::GetCallstackText() const
{
	if (!bHasSelected) { return LOCTEXT("NoSelStack", "(select an event)"); }
	return FText::FromString(NavLogUI::FormatCallstack(SelectedRecord.Callstack));
}

FReply SNavigationLoggerWindow::OnStartClicked()
{
#if WITH_SLATE_DEBUGGING
	FNavLogRecorderConfig Cfg;
	Cfg.BufferSize = PendingBufferSize;
	Cfg.bCaptureCallstack = bCaptureCallstack;
	Cfg.bCaptureCommonUIIntent = true;
	Cfg.bIgnoreOwnEvents = bIgnoreOwnEvents;
	Cfg.bCaptureNavCandidates = bCaptureNavCandidates;
	FSlateNavigationRecorder::Get().Start(Cfg);
	AllEntries.Reset();
	VisibleEntries.Reset();
	LastSeenSeq = -1;
	LastNextSeq = -1;
	BaseTimeSeconds = 0.0;   // re-anchor the relative Time column to this session's first event
	if (ListView.IsValid()) { ListView->RequestListRefresh(); }
#endif
	return FReply::Handled();
}

FReply SNavigationLoggerWindow::OnStopClicked()
{
#if WITH_SLATE_DEBUGGING
	FSlateNavigationRecorder::Get().Stop();
#endif
	return FReply::Handled();
}

FReply SNavigationLoggerWindow::OnClearClicked()
{
#if WITH_SLATE_DEBUGGING
	FSlateNavigationRecorder::Get().Clear();
#endif
	AllEntries.Reset();
	VisibleEntries.Reset();
	LastSeenSeq = -1;
	LastNextSeq = -1;
	bHasSelected = false;
	BaseTimeSeconds = 0.0;   // re-anchor the relative Time column after a Clear
	if (ListView.IsValid()) { ListView->RequestListRefresh(); }
	return FReply::Handled();
}

bool SNavigationLoggerWindow::IsRecordingChecked() const
{
#if WITH_SLATE_DEBUGGING
	return FSlateNavigationRecorder::Get().IsRecording();
#else
	return false;
#endif
}
FText SNavigationLoggerWindow::GetRecordToggleLabel() const
{
	return IsRecordingChecked() ? LOCTEXT("Stop", "Stop") : LOCTEXT("Start", "Start");
}
FSlateIcon SNavigationLoggerWindow::GetRecordToggleIcon() const
{
	// Verified to exist: "Icons.Toolbar.Play" / "Icons.Toolbar.Stop". If a name fails to resolve at
	// build time it renders as no icon (non-fatal); the labeled button still works.
	return IsRecordingChecked()
		? FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Toolbar.Stop")
		: FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Toolbar.Play");
}
void SNavigationLoggerWindow::OnToggleRecord()
{
	if (IsRecordingChecked()) { OnStopClicked(); }
	else                      { OnStartClicked(); }
}

TSharedRef<SWidget> SNavigationLoggerWindow::MakeFilterMenu()
{
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ false, nullptr);
	Menu.BeginSection(NAME_None, LOCTEXT("EventTypesHdr", "Event types"));
	if (const UEnum* E = StaticEnum<ENavLogEventType>())
	{
		for (int32 V = 0; V <= (int32)ENavLogEventType::FocusLost; ++V)
		{
			const FString Label = FString(NavLogTypes::EventTypeName((ENavLogEventType)V));
			Menu.AddMenuEntry(
				FText::FromString(Label), FText::GetEmpty(), FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([this, V]()
					{
						if (EnabledTypes.IsValidIndex(V)) { EnabledTypes[V] = !EnabledTypes[V]; RebuildVisible(); }
					}),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([this, V]() { return EnabledTypes.IsValidIndex(V) && EnabledTypes[V]; })),
				NAME_None, EUserInterfaceActionType::ToggleButton);
		}
	}
	Menu.EndSection();
	Menu.AddWidget(
		SNew(SBox).Padding(4).MinDesiredWidth(120.f)
		[
			SNew(SSpinBox<int32>).MinValue(-1).MaxValue(7).Value(FilterUser)
			.OnValueChanged_Lambda([this](int32 NewV){ FilterUser = NewV; RebuildVisible(); })
		],
		LOCTEXT("UserIdx", "User index"));
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SNavigationLoggerWindow::MakeOptionsMenu()
{
	FMenuBuilder Menu(false, nullptr);
	Menu.BeginSection(NAME_None, LOCTEXT("CaptureHdr", "Capture (applies on next Start)"));
	auto ToggleEntry = [&Menu](const FText& Label, TFunction<bool()> Get, TFunction<void()> Flip)
	{
		Menu.AddMenuEntry(Label, FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda(Flip), FCanExecuteAction(),
				FIsActionChecked::CreateLambda(Get)),
			NAME_None, EUserInterfaceActionType::ToggleButton);
	};
	ToggleEntry(LOCTEXT("CapCS", "Capture callstack"),
		[this](){ return bCaptureCallstack; }, [this](){ bCaptureCallstack = !bCaptureCallstack; });
	ToggleEntry(LOCTEXT("CapCand", "Capture nav candidates"),
		[this](){ return bCaptureNavCandidates; }, [this](){ bCaptureNavCandidates = !bCaptureNavCandidates; });
	ToggleEntry(LOCTEXT("IgnoreOwn", "Ignore Nav Logger's own events"),
		[this](){ return bIgnoreOwnEvents; }, [this](){ bIgnoreOwnEvents = !bIgnoreOwnEvents; });
	Menu.EndSection();
	Menu.AddWidget(
		SNew(SBox).Padding(4).MinDesiredWidth(120.f)
		[
			SNew(SSpinBox<int32>).MinValue(64).MaxValue(1048576).Value(PendingBufferSize)
			.OnValueChanged_Lambda([this](int32 NewV){ PendingBufferSize = NewV; })
		],
		LOCTEXT("BufSize", "Buffer size"));
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SNavigationLoggerWindow::BuildToolbar()
{
	FSlimHorizontalToolBarBuilder ToolbarBuilder(TSharedPtr<const FUICommandList>(), FMultiBoxCustomization::None);
	ToolbarBuilder.SetStyle(&FAppStyle::Get(), "SlimToolBar");

	// 1) Record start/stop toggle: dynamic label + icon, checked == recording.
	ToolbarBuilder.AddToolBarButton(
		FUIAction(
			FExecuteAction::CreateSP(this, &SNavigationLoggerWindow::OnToggleRecord),
			FCanExecuteAction(),
			FIsActionChecked::CreateSP(this, &SNavigationLoggerWindow::IsRecordingChecked)),
		NAME_None,
		MakeAttributeSP(this, &SNavigationLoggerWindow::GetRecordToggleLabel),
		TAttribute<FText>(),
		MakeAttributeSP(this, &SNavigationLoggerWindow::GetRecordToggleIcon),
		EUserInterfaceActionType::ToggleButton);

	// 2) Clear.
	ToolbarBuilder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateLambda([this](){ OnClearClicked(); })),
		NAME_None,
		LOCTEXT("Clear", "Clear"),
		LOCTEXT("ClearTT", "Clear all recorded events"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
		EUserInterfaceActionType::Button);

	// 3) Live search box (filters on From/To leaf substrings).
	ToolbarBuilder.AddToolBarWidget(
		SNew(SBox).MinDesiredWidth(180.f)
		[
			SNew(SSearchBox)
			.OnTextChanged_Lambda([this](const FText& T){ SearchLower = T.ToString().ToLower(); RebuildVisible(); })
		],
		LOCTEXT("SearchLbl", "Search"));

	// 4) Filter combo (event-type toggles + user index).
	ToolbarBuilder.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSP(this, &SNavigationLoggerWindow::MakeFilterMenu),
		LOCTEXT("Filter", "Filter"),
		LOCTEXT("FilterTT", "Filter which events are shown"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Filter"));

	// 5) Right-align everything that follows.
	ToolbarBuilder.AddWidget(SNew(SSpacer), NAME_None, true, HAlign_Right);

	// 6) Options combo (capture toggles + buffer size).
	ToolbarBuilder.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSP(this, &SNavigationLoggerWindow::MakeOptionsMenu),
		LOCTEXT("Options", "Options"),
		LOCTEXT("OptionsTT", "Capture options"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Toolbar.Settings"));

	// 7) Status readout.
	ToolbarBuilder.AddWidget(
		SNew(STextBlock).Text(this, &SNavigationLoggerWindow::GetStatusText),
		NAME_None, true);

	return ToolbarBuilder.MakeWidget();
}

EColumnSortMode::Type SNavigationLoggerWindow::GetSortModeForColumn(FName ColumnId) const
{
	if (ColumnId != SortColumn) { return EColumnSortMode::None; }
	return bSortAscending ? EColumnSortMode::Ascending : EColumnSortMode::Descending;
}

void SNavigationLoggerWindow::OnColumnSort(EColumnSortPriority::Type, const FName& ColumnId, EColumnSortMode::Type NewMode)
{
	SortColumn = ColumnId;
	bSortAscending = (NewMode != EColumnSortMode::Descending);
	SaveColumnConfig();
	RebuildVisible();
}

void SNavigationLoggerWindow::OnHiddenColumnsChanged() { SaveColumnConfig(); }

void SNavigationLoggerWindow::SaveColumnConfig() const
{
	if (!GConfig) { return; }
	const TCHAR* Section = TEXT("NavigationLoggerWindow");
	GConfig->SetString(Section, TEXT("SortColumn"), *SortColumn.ToString(), GEditorPerProjectIni);
	GConfig->SetBool(Section, TEXT("SortAscending"), bSortAscending, GEditorPerProjectIni);
	if (HeaderRow.IsValid())
	{
		TArray<FName> Hidden = HeaderRow->GetHiddenColumnIds();
		TArray<FString> AsStr; for (FName N : Hidden) { AsStr.Add(N.ToString()); }
		GConfig->SetString(Section, TEXT("HiddenColumns"), *FString::Join(AsStr, TEXT(",")), GEditorPerProjectIni);
	}
}

void SNavigationLoggerWindow::LoadColumnConfig()
{
	HiddenColumnsCfg.Reset();
	if (!GConfig)
	{
		HiddenColumnsCfg = { NavLogCol::Frame, NavLogCol::From, NavLogCol::Intent };
		return;
	}
	const TCHAR* Section = TEXT("NavigationLoggerWindow");
	FString S;
	if (GConfig->GetString(Section, TEXT("SortColumn"), S, GEditorPerProjectIni) && !S.IsEmpty()) { SortColumn = FName(*S); }
	GConfig->GetBool(Section, TEXT("SortAscending"), bSortAscending, GEditorPerProjectIni);
	FString Hidden;
	if (GConfig->GetString(Section, TEXT("HiddenColumns"), Hidden, GEditorPerProjectIni))
	{
		TArray<FString> Parts; Hidden.ParseIntoArray(Parts, TEXT(","));
		for (const FString& P : Parts) { if (!P.IsEmpty()) { HiddenColumnsCfg.Add(FName(*P)); } }
	}
	else
	{
		HiddenColumnsCfg = { NavLogCol::Frame, NavLogCol::From, NavLogCol::Intent };
	}
}

#undef LOCTEXT_NAMESPACE
