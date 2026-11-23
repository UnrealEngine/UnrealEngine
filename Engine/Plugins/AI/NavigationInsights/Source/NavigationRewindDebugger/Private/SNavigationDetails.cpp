// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationDetails.h"

#include "Algo/BinarySearch.h"
#include "Algo/Find.h"
#include "Algo/Sort.h"
#include "IRewindDebugger.h"
#include "ISettingsModule.h"
#include "Modules/ModuleManager.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingWidgets.h"
#include "NavigationPerfStats.h"
#include "NavigationRecordingControl.h"
#include "NavigationRewindSettings.h"
#include "SNavigationEventList.h"
#include "SNavigationPathfindingBrowser.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"

#define LOCTEXT_NAMESPACE "NavigationRewindDetails"

namespace UE::Navigation::Rewind
{
	static const FLinearColor DetailsDimColor(0.6f, 0.64f, 0.68f);
	static const FLinearColor DetailsZeroColor(0.4f, 0.4f, 0.4f);
	static const FLinearColor DetailsIssueColor(1.f, 0.6f, 0.65f);
	static const FLinearColor DetailsDirtyColor(1.f, 0.6f, 0.2f);
	static const FLinearColor DetailsWaitingColor(0.95f, 0.85f, 0.3f);
	static const FLinearColor DetailsRebuiltColor(0.3f, 0.8f, 0.45f);
	static const FLinearColor DetailsPolygonColor(0.35f, 0.6f, 1.f);

	/** The cursor counts as following a live recording when it is this close to the recording end. */
	static constexpr double GLiveTailToleranceSeconds = 0.1;
	static float GLiveDetailsRefreshSeconds = 1.0f;
	static FAutoConsoleVariableRef CVarLiveDetailsRefreshSeconds(
		TEXT("NavigationRewind.LiveDetailsRefreshSeconds"),
		GLiveDetailsRefreshSeconds,
		TEXT("Seconds between refreshes of the Details panel rows while the cursor follows a live recording and only model data changed. 0 refreshes on every model change."),
		ECVF_Default);

	/** Dirty source table row; the details panel builds each cell. */
	class SNavigationDirtySourceRow : public SMultiColumnTableRow<TSharedPtr<FNavigationDirtySourceSummary>>
	{
	public:
		SLATE_BEGIN_ARGS(SNavigationDirtySourceRow)
		{
		}
			SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(const FName&)>, MakeCell)
		SLATE_END_ARGS()

		void Construct(const FArguments& Arguments, const TSharedRef<STableViewBase>& Owner)
		{
			MakeCell = Arguments._MakeCell;
			FSuperRowType::Construct(FSuperRowType::FArguments(), Owner);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
		{
			return MakeCell(Column);
		}

	private:
		TFunction<TSharedRef<SWidget>(const FName&)> MakeCell;
	};
}

void SNavigationDetails::AddDividers(TArray<TSharedPtr<FNavigationEventRow>>& Rows, double TrimmedBefore,
	uint64 SessionGeneration, const FString& CutReason)
{
	TArray<TSharedPtr<FNavigationEventRow>> Dividers;
	TMap<double, int32> SnapshotOmitted;
	Rows.RemoveAll([&Dividers, &SnapshotOmitted](const TSharedPtr<FNavigationEventRow>& Row)
	{
		if (Row->Kind != ENavigationRecordKind::Baseline)
		{
			return false;
		}

		// Each mesh records a Begin and an End row per recording start; one divider per start time stands for all of them.
		FNavigationStateEvent Event;
		if (!FNavigationStateModel::DecodeRow(Row->ObjectId.GetMainId(), Row->RecordingTime, Row->Message, Event))
		{
			return true;
		}

		SnapshotOmitted.FindOrAdd(Row->RecordingTime) += Event.SnapshotOmitted;
		if (Event.bReset && !Dividers.ContainsByPredicate([&Row](const TSharedPtr<FNavigationEventRow>& Divider)
		{
			return Divider->RecordingTime == Row->RecordingTime;
		}))
		{
			TSharedRef<FNavigationEventRow> Divider = MakeShared<FNavigationEventRow>(*Row);
			Divider->Source.Reset();
			Divider->SourcePath.Reset();
			Dividers.Add(MoveTemp(Divider));
		}
		return true;
	});

	for (const TSharedPtr<FNavigationEventRow>& Divider : Dividers)
	{
		const int32 Omitted = SnapshotOmitted.FindRef(Divider->RecordingTime);
		Divider->Message = Omitted > 0 ?
			FString::Printf(TEXT("Recording started at %.2f s (navmesh snapshot taken; it skipped %d dirty areas and tiles to stay small)"),
				Divider->RecordingTime, Omitted) :
			FString::Printf(TEXT("Recording started at %.2f s (navmesh snapshot taken)"), Divider->RecordingTime);
	}


	if (TrimmedBefore != -DBL_MAX)
	{
		TSharedRef<FNavigationEventRow> Divider = MakeShared<FNavigationEventRow>();
		Divider->Kind = ENavigationRecordKind::Baseline;
		Divider->bFoldedHistoryDivider = true;
		Divider->RecordingTime = TrimmedBefore;
		Divider->SessionGeneration = SessionGeneration;
		Divider->Message = FNavigationStateModel::FormatFoldedHistory(TrimmedBefore);
		if (!CutReason.IsEmpty())
		{
			Divider->Message += FString::Printf(TEXT(" (%s)"), *CutReason);
		}
		Dividers.Add(MoveTemp(Divider));
	}

	Rows.Append(MoveTemp(Dividers));
	Algo::StableSortBy(Rows, [](const TSharedPtr<FNavigationEventRow>& Row)
	{
		return -Row->RecordingTime;
	});
}

void SNavigationDetails::Construct(const FArguments& Arguments)
{
	using namespace UE::Navigation::Rewind;
	Model = Arguments._Model;
	CachedSessionGeneration = Model->GetSessionGeneration();
	SelectedObjectId = Model->SelectedObjectId;
	// Without a chosen mesh, the model's preference is kept so it can come back once its recording is read again.
	if (Model->IsMeshEligible(Arguments._ObjectId.GetMainId()))
	{
		SelectedObjectId = Arguments._ObjectId;
		Model->SelectMesh(SelectedObjectId);
	}

	WorldId = Model->SelectedWorldId;
	if (!Model->SelectedSource.IsEmpty())
	{
		SelectedTab = EDetailsTab::Events;
	}

	TSharedRef<SWrapBox> Counters = SNew(SWrapBox).UseAllottedSize(true);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Counters->AddSlot().Padding(0.f, 0.f, 12.f, 0.f)
		[
			SNew(STextBlock).Text_Lambda([this, Index]()
			{
				if (Index >= 4)
				{
					const uint64 Value = Index == 4 ? PathfindingCounts.Queries : Index == 5 ? PathfindingCounts.Failed : PathfindingCounts.Partial;
					return FText::Format(Index == 4 ? LOCTEXT("QueryCount", "{0} retained pathfinds") :
						Index == 5 ? LOCTEXT("FailedCount", "{0} failed") : LOCTEXT("PartialCount", "{0} partial"), FText::AsNumber(Value));
				}

				const int32 Count = GetCount(Index);
				switch (Index)
				{
				case 0:
					return FText::Format(LOCTEXT("CountWaiting", "{0} {0}|plural(one=tile,other=tiles) waiting"), Count);
				case 1:
					return FText::Format(LOCTEXT("CountRebuilding", "{0} {0}|plural(one=tile,other=tiles) rebuilding"), Count);
				case 2:
					return FText::Format(LOCTEXT("CountRebuilt", "{0} {0}|plural(one=tile,other=tiles) rebuilt ({1} s)"), Count,
						FText::AsNumber(GetDefault<UNavigationRewindSettings>()->RebuiltTileHold));
				default:
					return Count == 1 ? LOCTEXT("CountIssue", "1 issue") : FText::Format(LOCTEXT("CountIssues", "{0} issues"), Count);
				}
			})
			.ColorAndOpacity_Lambda([this, Index]()
			{
				if (Index >= 4)
				{
					return FSlateColor(PathfindingCounts.Queries ? FLinearColor::White : DetailsZeroColor);
				}

				const int32 Count = GetCount(Index);
				return FSlateColor(Count == 0 ? DetailsZeroColor : Index == 3 ? DetailsIssueColor : FLinearColor::White);
			})
			.ToolTipText(LOCTEXT("PathfindCountScope", "Counts use retained pathfinds in this recorded world/navmesh through the cursor. Earlier folded pathfinds are excluded. Failed and partial can overlap."))
		];
	}

	TSharedRef<SHorizontalBox> Tabs = SNew(SHorizontalBox);
	const int32 TabCount = static_cast<int32>(EDetailsTab::Count);
	for (int32 Index = 0; Index < TabCount; ++Index)
	{
		const EDetailsTab Tab = static_cast<EDetailsTab>(Index);
		Tabs->AddSlot().FillWidth(1.f).Padding(1.f, 0.f)
		[
			SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox").HAlign(HAlign_Center)
			.IsChecked_Lambda([this, Tab]()
			{
				return SelectedTab == Tab ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this, Tab](ECheckBoxState)
			{
				SelectedTab = Tab;
			})
			[
				SNew(STextBlock).Text_Lambda([this, Tab]()
				{
					switch (Tab)
					{
					case EDetailsTab::Issues:
						return CursorState.bFolded ? LOCTEXT("IssuesTabFolded", "Issues") :
							FText::Format(LOCTEXT("IssuesTab", "Issues ({0})"), IssueCount);
					case EDetailsTab::Dirty:
						return CursorState.bFolded ? LOCTEXT("DirtyTabFolded", "Dirty") :
							FText::Format(LOCTEXT("DirtyTab", "Dirty ({0})"), SourceRows.Num());
					case EDetailsTab::Events:
						return LOCTEXT("EventsTab", "Events");
					default:
						return FText::GetEmpty();
					}
				})
			]
		];
	}
	Tabs->AddSlot().AutoWidth().Padding(4.f, 0.f)
	[
		SNew(SButton).Text(LOCTEXT("Settings", "Settings"))
		.OnClicked_Lambda([]()
		{
			const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
			FModuleManager::LoadModuleChecked<ISettingsModule>("Settings").ShowViewer(
				"Editor", Settings->GetCategoryName(), Settings->GetSectionName());
			return FReply::Handled();
		})
	];

	TSharedRef<SHorizontalBox> Chips = SNew(SHorizontalBox);
	const FText ChipLabels[] = {LOCTEXT("Dirty", "Dirty"), LOCTEXT("Built", "Rebuilt"),
		LOCTEXT("IssueEvents", "Issues"), LOCTEXT("PolygonEvents", "Polygons")};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ChipLabels); ++Index)
	{
		const int32 Mask = 1 << Index;
		const FText Label = ChipLabels[Index];
		Chips->AddSlot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked_Lambda([this, Mask]()
			{
				return (EventChips & Mask) != 0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			}).OnCheckStateChanged_Lambda([this, Mask](ECheckBoxState State)
			{
				EventChips = State == ECheckBoxState::Checked ? EventChips | Mask : EventChips & ~Mask;
				RefreshRows();
			})
			[
				SNew(STextBlock).Text_Lambda([this, Index, Label]()
				{
					return FText::Format(LOCTEXT("ChipCount", "{0} {1}"), Label, ChipCounts[Index]);
				})
			]
		];
	}

	const TSharedRef<SWidget> Header = SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder")).Padding(6.f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SAssignNew(WorldLabel, STextBlock).Visibility(EVisibility::Collapsed).Text(this, &SNavigationDetails::GetWorldLabel).ColorAndOpacity(DetailsDimColor)
			.AutoWrapText(true)
			.ToolTip(SNew(SToolTip)
			[
				SAssignNew(WorldHint, STextBlock).Text(this, &SNavigationDetails::GetWorldHint).AutoWrapText(true)
			])
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock).ColorAndOpacity(DetailsWaitingColor).AutoWrapText(true)
			.Visibility_Lambda([this]()
			{
				return DroppedRecords > 0. ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([this]()
			{
				return FText::Format(LOCTEXT("DroppedRecords",
					"Incomplete data: the game dropped {0} {0}|plural(one=record,other=records) to stay within its memory budget."),
					static_cast<int64>(DroppedRecords));
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock).ColorAndOpacity(DetailsWaitingColor).AutoWrapText(true)
			.Visibility_Lambda([this]()
			{
				return CursorState.bFolded ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([this]()
			{
				return FText::FromString(GetFoldedNotice());
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SAssignNew(MeshSelector, SComboBox<TSharedPtr<FNavigationMeshChoice>>)
				.ReselectionTriggersOnSelectionChanged(true)
				.OptionsSource(&MeshChoices).OnSelectionChanged(this, &SNavigationDetails::OnMeshSelected)
				.OnGenerateWidget_Lambda([](TSharedPtr<FNavigationMeshChoice> Choice)
				{
					return SNew(STextBlock).Text_Lambda([Choice]() { return FText::FromString(Choice->Label); });
				})[SNew(STextBlock).Text(this, &SNavigationDetails::GetSelectionText)]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Mono", 9)).Text_Lambda([this]()
				{
					return FText::FromString(FString::Printf(TEXT("at %.2f s"), CursorState.Time));
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox).Visibility(EVisibility::Collapsed).ToolTipText(FNavigationRecordingControl::GetPolygonsRecordingTooltip())
				.IsChecked_Lambda([]()
				{
					// Shows the requested state so a click outside a recording is visible; the status word reports
					// whether the target applied it.
					const FNavigationPolygonControlStatus Status = FNavigationRecordingControl::GetStatus();
					if (Status.State == ENavigationPolygonControlState::Pending)
					{
						return ECheckBoxState::Undetermined;
					}

					return Status.bDesiredEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				}).OnCheckStateChanged_Lambda([](ECheckBoxState)
				{
					const FNavigationPolygonControlStatus Status = FNavigationRecordingControl::GetStatus();
					FNavigationRecordingControl::SetPolygonsEnabled(!Status.bDesiredEnabled);
				})[SNew(STextBlock).Text(LOCTEXT("RecordPolygons", "Record polygons around players"))]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f)
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(FMargin(6.f, 0.f))
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.Text(this, &SNavigationDetails::GetPolygonStatusWord)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton).Text(LOCTEXT("Retry", "Retry")).ContentPadding(FMargin(4.f, 0.f))
				.Visibility_Lambda([]()
				{
					return FNavigationRecordingControl::GetStatus().State == ENavigationPolygonControlState::TimedOut ?
						EVisibility::Visible : EVisibility::Collapsed;
				})
				.OnClicked_Lambda([]()
				{
					FNavigationRecordingControl::SetPolygonsEnabled(FNavigationRecordingControl::GetStatus().bDesiredEnabled);
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock).Text_Lambda([this]()
			{
				FString Sentence = GetPolygonStatusSentence().ToString();
				const int32 Separator = Sentence.Find(TEXT(". "));
				return Separator != INDEX_NONE ?
					FText::FromString(Sentence.Left(Separator + 1)) : FText::FromString(Sentence);
			}).ToolTipText(this, &SNavigationDetails::GetPolygonStatusSentence).ColorAndOpacity(DetailsDimColor).AutoWrapText(true)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock).Text_Lambda([]()
			{
				return GetNextRecordingText(FNavigationRecordingControl::GetStatus());
			}).Visibility_Lambda([this]()
			{
				return IsCompletedSession() ? EVisibility::Visible : EVisibility::Collapsed;
			}).ColorAndOpacity(DetailsDimColor).AutoWrapText(true)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SBox).Visibility_Lambda([this]()
			{
				return CursorState.bFolded ? EVisibility::Collapsed : EVisibility::Visible;
			})[Counters]
		]
	];

	const TSharedRef<SWidget> IssuesTab = SNew(SScrollBox)
		+ SScrollBox::Slot()[SAssignNew(IssuesPanel, SVerticalBox)]
		+ SScrollBox::Slot().Padding(2.f, 4.f)
		[
			SNew(STextBlock).ColorAndOpacity(DetailsDimColor).AutoWrapText(true)
			.Text(LOCTEXT("IssuesFooter", "Active issues at the cursor, newest first. Resolved issues stay in Events."))
		];

	const TSharedRef<SWidget> DirtyTab = SNew(SVerticalBox)
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SAssignNew(SourceList, SListView<TSharedPtr<FNavigationDirtySourceSummary>>)
			.ListItemsSource(&SourceRows)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(this, &SNavigationDetails::GenerateSourceRow)
			.OnMouseButtonClick_Lambda([this](TSharedPtr<FNavigationDirtySourceSummary> Source)
			{
				if (Source && IsCurrentSession() && WorldId == Model->SelectedWorldId)
				{
					SelectSource(Source->Source);
					SelectedTab = EDetailsTab::Events;
				}
			})
			.HeaderRow
			(
				SNew(SHeaderRow)
				+ SHeaderRow::Column("Source").FillWidth(1.f).DefaultLabel_Lambda([this]()
				{
					int32 Requests = 0;
					for (const TSharedPtr<FNavigationDirtySourceSummary>& Source : SourceRows)
					{
						Requests += Source->Totals.Requests;
					}
					return FText::Format(LOCTEXT("SourceColumn", "Source ({0} requests)"), Requests);
				})
				+ SHeaderRow::Column("Times").FixedWidth(48.f).DefaultLabel(LOCTEXT("TimesColumn", "Times"))
				+ SHeaderRow::Column("Last").FixedWidth(80.f).DefaultLabel(LOCTEXT("LastColumn", "Last"))
				+ SHeaderRow::Column("Tiles").FixedWidth(40.f).DefaultLabel(LOCTEXT("TilesColumn", "Tiles"))
				+ SHeaderRow::Column("Actions").FixedWidth(150.f).DefaultLabel(FText())
			)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(2.f, 4.f)
		[
			SNew(STextBlock).ColorAndOpacity(DetailsDimColor).AutoWrapText(true)
			.Text(LOCTEXT("DirtyFooter", "Newest first. Click a row to see only its events and boxes."))
		];

	const TSharedRef<SWidget> EventsTab = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Chips]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
		[SNew(SSearchBox).HintText(LOCTEXT("SearchHint", "Search source or message")).OnTextChanged(this, &SNavigationDetails::OnFilterChanged)]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder")).Padding(FMargin(6.f, 2.f))
			.Visibility_Lambda([this]()
			{
				return Model->SelectedSource.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text_Lambda([this]()
					{
						const TSharedPtr<FNavigationDirtySourceSummary>* const Source = SourceRows.FindByPredicate(
							[this](const TSharedPtr<FNavigationDirtySourceSummary>& Row)
						{
							return Row->Source == Model->SelectedSource;
						});
						return FText::Format(LOCTEXT("OnlySource", "Only {0}"), FText::FromString(FNavigationObjectResolver::GetDisplayName(
							Source ? (*Source)->SourcePath : FString(), Model->SelectedSource)));
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("ClearFilter", "Clear")).ContentPadding(FMargin(4.f, 0.f)).OnClicked_Lambda([this]()
					{
						SelectSource(FString());
						return FReply::Handled();
					})
				]
			]
		]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(0.f, 4.f)
		[
			SAssignNew(EventList, SNavigationEventList)
			.ListItemsSource(&VisibleEventRows)
			.OnGenerateRow(this, &SNavigationDetails::GenerateRow)
			.OnMouseButtonClick(this, &SNavigationDetails::OnEventClicked)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SExpandableArea).InitiallyCollapsed(true)
			.Visibility_Lambda([this]() { return EngineEventRows.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.HeaderContent()[SNew(STextBlock).Text(LOCTEXT("EngineDetails", "Engine details"))]
			.BodyContent()
			[SNew(SBox).HeightOverride(180.f)
			[SAssignNew(EngineEventList, SNavigationEventList).ListItemsSource(&EngineEventRows)
			.OnGenerateRow(this, &SNavigationDetails::GenerateRow)
			.OnMouseButtonClick(this, &SNavigationDetails::OnEventClicked)]]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(2.f, 0.f)
		[
			SNew(STextBlock).ColorAndOpacity(DetailsDimColor)
			.Text(LOCTEXT("EventsFooter", "Newest first. Click an event to move the cursor there and pin its item in the viewport."))
		];

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f)[Header]
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f)
		[SAssignNew(PathfindingBrowser, SNavigationPathfindingBrowser).Model(Model)]
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 0.f)[Tabs]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(4.f)
		[
			SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]()
			{
				return static_cast<int32>(SelectedTab);
			})
			+ SWidgetSwitcher::Slot()[IssuesTab]
			+ SWidgetSwitcher::Slot()[DirtyTab]
			+ SWidgetSwitcher::Slot()[EventsTab]
		]
	];
}

bool SNavigationDetails::IsSelected(uint64 NavDataId) const
{
	return IsCurrentSession() && Model->IsMeshEligible(NavDataId)
		&& (SelectedObjectId.GetMainId() == 0 || SelectedObjectId.GetMainId() == NavDataId);
}

bool SNavigationDetails::IsCurrentSession() const
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	return Debugger && Model->IsSessionCurrent(Debugger->GetAnalysisSessionAsShared(), CachedSessionGeneration);
}

bool SNavigationDetails::IsModelSessionCurrent() const
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	return Debugger && Model->IsSessionCurrent(Debugger->GetAnalysisSessionAsShared(), Model->GetSessionGeneration());
}

FText SNavigationDetails::GetWorldLabel() const
{
	return FText::FromString(IsModelSessionCurrent() ? Model->GetWorldSelection().Label : FNavigationWorldSelectionResult().Label);
}

FText SNavigationDetails::GetWorldHint() const
{
	return FText::FromString(IsModelSessionCurrent() ? Model->GetWorldSelection().Hint : FString());
}

void SNavigationDetails::CollectDiagnostics(bool bDiagnosticsEnabled, TArray<FString>& OutLines) const
{
	if (!bDiagnosticsEnabled)
	{
		return;
	}

	const FString Label = WorldLabel ? WorldLabel->GetText().ToString().Left(512) : FString();
	if (PathfindingBrowser)
	{
		PathfindingBrowser->CollectDiagnostics(OutLines);
	}
	const FString Hint = WorldHint ? WorldHint->GetText().ToString().Left(2048) : FString();
	OutLines.Add(FString::Printf(
		TEXT("NavigationDetailsWidget instantiated=1 generation=%llu current_session=%d world=%llu label_valid=%d label=\"%s\" hint=\"%s\" choices=%d"),
		CachedSessionGeneration, IsCurrentSession(), WorldId, WorldLabel.IsValid(), *Label, *Hint, MeshChoices.Num()));

	static const TCHAR* const TabNames[] = {TEXT("issues"), TEXT("dirty"), TEXT("events")};
	OutLines.Add(FString::Printf(
		TEXT("NavigationDetailsView tab=%s issues=%d sources=%d events=%d issue_builds=%d dropped=%.0f waiting_tiles=%d rebuilding_tiles=%d rebuilt_tiles=%d folded_notice=\"%s\""),
		TabNames[static_cast<int32>(SelectedTab)], IssueCount, SourceRows.Num(), FilteredRows.Num(), IssueBuilds, DroppedRecords,
		TileCounts[0], TileCounts[1], TileCounts[2], *GetFoldedNotice()));
}

bool SNavigationDetails::CanDeferLiveRefresh(bool bFollowingLive, bool bSelectionChanged, double Now,
	double LastRefreshTime, double RefreshSeconds)
{
	return bFollowingLive && !bSelectionChanged && RefreshSeconds > 0. && Now - LastRefreshTime < RefreshSeconds;
}

void SNavigationDetails::Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime)
{
	SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
	UE::Navigation::Rewind::Perf::FScope TickPerfScope(UE::Navigation::Rewind::Perf::ESlot::DetailsTick);
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Debugger || !Model->IsSessionCurrent(Debugger->GetAnalysisSessionAsShared(), Model->GetSessionGeneration()))
	{
		CursorState = FNavigationCursorState();
		CachedRevision = MAX_uint64;
		bLastReadAtLiveTail = false;
		FilteredRows.Reset();
		MeshChoices.Reset();
		CachedRegistryRevision = MAX_uint64;
		CachedEligibleMeshesRevision = MAX_uint64;
		CachedMeshChoicesRevision = MAX_uint64;
		SourceRows.Reset();
		IssueCount = 0;
		PathfindingCounts = {};
		IssuesKey = 0;
		DroppedRecords = 0.;
		PolygonSnapshots = 0;
		PolygonSnapshotsTotal = 0;
		FMemory::Memzero(ChipCounts);
		FMemory::Memzero(TileCounts);
		VisibleEventRows.Reset();
		EngineEventRows.Reset();
		EngineEventList->RequestListRefresh();
		EventList->RequestListRefresh();
		SourceList->RequestListRefresh();
		MeshSelector->RefreshOptions();
		IssuesPanel->ClearChildren();
		return;
	}

	if (CachedSessionGeneration != Model->GetSessionGeneration())
	{
		CachedSessionGeneration = Model->GetSessionGeneration();
		CachedRevision = MAX_uint64;
		bLastReadAtLiveTail = false;
		CachedRegistryRevision = MAX_uint64;
		CachedEligibleMeshesRevision = MAX_uint64;
	}

	const bool bSelectionChanged = SelectedObjectId != Model->SelectedObjectId || WorldId != Model->SelectedWorldId;
	if (WorldId != Model->SelectedWorldId)
	{
		SourceRows.Reset();
	}
	SelectedObjectId = Model->SelectedObjectId;
	WorldId = Model->SelectedWorldId;
	const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
	const double ScrubTime = Debugger->GetScrubTime();
	// While the cursor follows a live recording, the time and the model revision change every frame.
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Debugger->GetAnalysisSessionAsShared();
	const bool bAtLiveTail = Session && !Session->IsAnalysisComplete()
		&& ScrubTime >= Debugger->GetRecordingDuration() - UE::Navigation::Rewind::GLiveTailToleranceSeconds;
	const bool bFollowingLive = bAtLiveTail && bLastReadAtLiveTail;
	if ((CursorState.Time != ScrubTime || CachedRevision != Model->Revision
		|| LastSource != Model->SelectedSource || bSelectionChanged)
		&& !CanDeferLiveRefresh(bFollowingLive, bSelectionChanged || LastSource != Model->SelectedSource, CurrentTime,
			LastLiveRefreshTime, FMath::Max<double>(UE::Navigation::Rewind::GLiveDetailsRefreshSeconds, LastRefreshSeconds * 100.)))
	{
		bLastReadAtLiveTail = bAtLiveTail;
		LastLiveRefreshTime = CurrentTime;
		UE::Navigation::Rewind::Perf::FScope RefreshPerfScope(UE::Navigation::Rewind::Perf::ESlot::DetailsRefresh);
		// A refresh that took long waits longer, so following a live recording never spends more than about 1% of the time here.
		const double RefreshStartTime = FPlatformTime::Seconds();
		ON_SCOPE_EXIT
		{
			LastRefreshSeconds = FPlatformTime::Seconds() - RefreshStartTime;
		};
		{
			UE::Navigation::Rewind::Perf::FScope ReadPerfScope(UE::Navigation::Rewind::Perf::ESlot::DetailsRead);
			Model->StateModel.ReadAt(ScrubTime, 1., CursorState);
		}
		CursorState.bFolded = Debugger->GetScrubTime() < FMath::Max(
			Model->GetEventsFoldedBefore(Model->SelectedObjectId.GetMainId()),
			Model->StateModel.GetTrimmedBefore(Model->SelectedObjectId.GetMainId()));
		CachedRevision = Model->Revision;
		LastSource = Model->SelectedSource;
		{
			UE::Navigation::Rewind::Perf::FScope RowsPerfScope(UE::Navigation::Rewind::Perf::ESlot::DetailsRows);
			RefreshRows();
		}
		{
			UE::Navigation::Rewind::Perf::FScope IssuesPerfScope(UE::Navigation::Rewind::Perf::ESlot::DetailsIssues);
			RefreshIssuesAndSources();
		}
	}
	if (CurrentTime >= NextDroppedCheck)
	{
		// The counts scan every recorded metric sample and state event, too slow for every frame and only needed for header lines.
		NextDroppedCheck = CurrentTime + 0.5;
		DroppedRecords = WorldId || SelectedObjectId.GetMainId() ?
			Model->GetDroppedRecordsAt(WorldId, SelectedObjectId, CursorState.Time) : 0.;
		double KBPerSecond = 0.;
		Model->GetPolygonStatsAt(CursorState.Time, SelectedObjectId.GetMainId(), PolygonSnapshots, KBPerSecond);
		if (IsCompletedSession())
		{
			Model->GetPolygonStatsAt(DBL_MAX, SelectedObjectId.GetMainId(), PolygonSnapshotsTotal, KBPerSecond);
		}
	}
	const bool bRegistryChanged = CachedRegistryRevision != Model->RegistryRevision
		|| CachedEligibleMeshesRevision != Model->EligibleMeshesRevision;
	if (bRegistryChanged || CachedMeshChoicesRevision != Model->Revision
		|| CachedMeshChoicesSelection != SelectedObjectId.GetMainId())
	{
		CachedRegistryRevision = Model->RegistryRevision;
		CachedEligibleMeshesRevision = Model->EligibleMeshesRevision;
		CachedMeshChoicesRevision = Model->Revision;
		CachedMeshChoicesSelection = SelectedObjectId.GetMainId();
		TArray<FNavigationMeshEntry> Entries;
		UE::Navigation::Rewind::GatherNavmeshChoices(*Model, SelectedObjectId.GetMainId(), Entries);
		const auto GetChoiceLabel = [](const FNavigationMeshEntry& Entry)
		{
			return Entry.GetLabel();
		};
		bool bSameOrder = !MeshChoices.IsEmpty() && MeshChoices.Num() == Entries.Num() + 1
			&& MeshChoices[0]->SessionGeneration == CachedSessionGeneration && MeshChoices[0]->WorldId == WorldId;
		for (int32 Index = 0; bSameOrder && Index < Entries.Num(); ++Index)
		{
			bSameOrder = MeshChoices[Index + 1]->ObjectId == Entries[Index].ObjectId;
		}

		if (bSameOrder)
		{
			for (int32 Index = 0; Index < Entries.Num(); ++Index)
			{
				MeshChoices[Index + 1]->BaseLabel = GetChoiceLabel(Entries[Index]);
			}
		}
		else
		{
			MeshChoices.Reset();
			TSharedRef<FNavigationMeshChoice> All = MakeShared<FNavigationMeshChoice>();
			All->Label = TEXT("All recorded navmeshes");
			All->SessionGeneration = CachedSessionGeneration;
			All->WorldId = WorldId;
			MeshChoices.Add(All);
			for (const FNavigationMeshEntry& Entry : Entries)
			{
				TSharedRef<FNavigationMeshChoice> Choice = MakeShared<FNavigationMeshChoice>();
				Choice->ObjectId = Entry.ObjectId;
				Choice->SessionGeneration = CachedSessionGeneration;
				Choice->WorldId = WorldId;
				Choice->BaseLabel = GetChoiceLabel(Entry);
				Choice->Label = Choice->BaseLabel;
				MeshChoices.Add(Choice);
			}

			MeshSelector->RefreshOptions();
		}
	}
	const TSharedPtr<FNavigationMeshChoice>* const SelectedChoice = MeshChoices.FindByPredicate([this](const TSharedPtr<FNavigationMeshChoice>& Choice)
	{
		return Choice->ObjectId == SelectedObjectId;
	});
	if (SelectedChoice && MeshSelector->GetSelectedItem() != *SelectedChoice)
	{
		MeshSelector->SetSelectedItem(*SelectedChoice);
	}
	for (const TSharedPtr<FNavigationMeshChoice>& Choice : MeshChoices)
	{
		const FNavigationCursorMesh* const State = CursorState.Meshes.Find(Choice->ObjectId.GetMainId());
		if (Choice->ObjectId.GetMainId() != 0)
		{
			Choice->Label = Choice->BaseLabel + (State && State->bRemoved ?
				FString::Printf(TEXT(" (removed at %.3f s)"), State->RemovedTime) : FString());
		}
	}
}

void SNavigationDetails::LimitEventRows(TArray<TSharedPtr<FNavigationEventRow>>& Rows, double CutTime)
{
	if (Rows.Num() <= FNavigationEventReadModel::DisplayEventLimit)
	{
		return;
	}
	const TSharedPtr<FNavigationEventRow>* const Divider = Rows.FindByPredicate(
		[CutTime](const TSharedPtr<FNavigationEventRow>& Row)
		{
			return Row->Kind == ENavigationRecordKind::Baseline && Row->RecordingTime == CutTime;
		});
	const TSharedPtr<FNavigationEventRow> Cut = Divider ? *Divider : nullptr;
	Rows.SetNum(FNavigationEventReadModel::DisplayEventLimit);
	if (Cut && !Rows.Contains(Cut))
	{
		Rows.Last() = Cut;
	}
}

bool SNavigationDetails::IsRequestRelatedToEvent(const FNavigationDirtyRequest& Request, const FNavigationEventRow& Row)
{
	return Request.Time <= Row.RecordingTime
		&& (Request.CompletedTime < 0. || Row.RecordingTime <= Request.CompletedTime)
		&& Request.MarksTile(Row.Tile, Row.Bounds);
}

void SNavigationDetails::RefreshRows()
{
	const double Begin = CursorState.Time - GetDefault<UNavigationRewindSettings>()->HistoryShownSeconds;
	Model->FilterEvents(WorldId, SelectedObjectId, NAME_None, FString(), FilteredRows, Begin, CursorState.Time);
	FMemory::Memzero(ChipCounts);
	struct FSourceRequestRange
	{
		TArray<const FNavigationDirtyRequest*> Requests;
		TArray<double> LatestCompletions;

		void Build()
		{
			Algo::SortBy(Requests, &FNavigationDirtyRequest::Time);
			LatestCompletions.Init(-DBL_MAX, Requests.Num() * 4);
			if (!Requests.IsEmpty())
			{
				BuildCompletions(0, 0, Requests.Num());
			}
		}

		double BuildCompletions(int32 Node, int32 Begin, int32 End)
		{
			if (End - Begin == 1)
			{
				LatestCompletions[Node] = Requests[Begin]->CompletedTime < 0. ? DBL_MAX : Requests[Begin]->CompletedTime;
			}
			else
			{
				const int32 Middle = (Begin + End) / 2;
				LatestCompletions[Node] = FMath::Max(BuildCompletions(Node * 2 + 1, Begin, Middle),
					BuildCompletions(Node * 2 + 2, Middle, End));
			}
			return LatestCompletions[Node];
		}

		bool IsRelated(int32 Node, int32 Begin, int32 End, const FNavigationEventRow& Row) const
		{
			if (Requests[Begin]->Time > Row.RecordingTime || LatestCompletions[Node] < Row.RecordingTime)
			{
				return false;
			}
			if (End - Begin == 1)
			{
				return SNavigationDetails::IsRequestRelatedToEvent(*Requests[Begin], Row);
			}
			const int32 Middle = (Begin + End) / 2;
			return IsRelated(Node * 2 + 1, Begin, Middle, Row) || IsRelated(Node * 2 + 2, Middle, End, Row);
		}

		bool IsRelated(const FNavigationEventRow& Row) const
		{
			return !Requests.IsEmpty() && IsRelated(0, 0, Requests.Num(), Row);
		}
	};
	struct FSourceRequests
	{
		TMap<FIntPoint, FSourceRequestRange> Columns;
		FSourceRequestRange Inexact;
	};
	TMap<uint64, FSourceRequests> SourceRequests;
	if (!Model->SelectedSource.IsEmpty())
	{
		for (const TPair<uint64, FNavigationCursorMesh>& Mesh : CursorState.Meshes)
		{
			FSourceRequests& Requests = SourceRequests.FindOrAdd(Mesh.Key);
			for (const FNavigationDirtyRequest& Request : Mesh.Value.DirtyRequests)
			{
				if (Request.Source != Model->SelectedSource || Request.Time > CursorState.Time
					|| (Request.CompletedTime >= 0. && Request.CompletedTime < Begin))
				{
					continue;
				}

				if (Request.HasAllMarkedTiles())
				{
					for (const FIntPoint& Column : Request.GetMarkedTiles())
					{
						Requests.Columns.FindOrAdd(Column).Requests.Add(&Request);
					}
				}
				else
				{
					Requests.Inexact.Requests.Add(&Request);
				}
			}

			for (TPair<FIntPoint, FSourceRequestRange>& Column : Requests.Columns)
			{
				Column.Value.Build();
			}

			Requests.Inexact.Build();
		}
	}

	FilteredRows.RemoveAll([this, &SourceRequests](const TSharedPtr<FNavigationEventRow>& Row)
	{
		if (!IsCurrentSession() || !Model->IsMeshEligible(Row->ObjectId.GetMainId())
			|| Row->SessionGeneration != CachedSessionGeneration || Row->RecordingTime > CursorState.Time)
		{
			return true;
		}
		if (Row->Kind == ENavigationRecordKind::Baseline)
		{
			return false;
		}
		if (!TextFilter.IsEmpty() && !GetEventDisplayText(*Row).Contains(TextFilter)
			&& !Row->Message.Contains(TextFilter)
			&& !FNavigationObjectResolver::GetDisplayName(Row->SourcePath, Row->Source).Contains(TextFilter))
		{
			return true;
		}
		if (!Model->SelectedSource.IsEmpty() && Row->Source != Model->SelectedSource)
		{
			const FSourceRequests* const Requests = SourceRequests.Find(Row->ObjectId.GetMainId());
			bool bRelated = false;
			if (Requests && Row->Bounds.IsValid && (Row->Kind == ENavigationRecordKind::Tiles || Row->Kind == ENavigationRecordKind::Polygons))
			{
				const FSourceRequestRange* const Column = Requests->Columns.Find(
					FIntPoint(Row->Tile.X, Row->Tile.Y));
				bRelated = (Column && Column->IsRelated(*Row)) || Requests->Inexact.IsRelated(*Row);
			}
			if (!bRelated)
			{
				return true;
			}
		}
		int32 Chip = Row->Kind == ENavigationRecordKind::Dirty ? 0 :
			Row->Kind == ENavigationRecordKind::Issue ? 2 : Row->Kind == ENavigationRecordKind::Polygons ? 3 : INDEX_NONE;
		if (Row->Kind == ENavigationRecordKind::Tiles)
		{
			FNavigationStateEvent Event;
			// The Events tab's Rebuilt chip intentionally excludes queued, running, and removed tile rows.
			if (FNavigationStateModel::DecodeRow(Row->ObjectId.GetMainId(), Row->RecordingTime, Row->Message, Event)
				&& Event.TileState == ENavigationTileState::Rebuilt)
			{
				Chip = 1;
			}
		}
		if (Chip == INDEX_NONE)
		{
			return true;
		}

		++ChipCounts[Chip];
		return (EventChips & (1 << Chip)) == 0;
	});

	const double Cut = Model->GetEventsFoldedBefore(Model->SelectedObjectId.GetMainId());
	const double ShownCut = Cut <= CursorState.Time ? Cut : -DBL_MAX;
	AddDividers(FilteredRows, ShownCut, Model->GetSessionGeneration(), Model->GetHistoryCutReason());
	const TArray<TSharedPtr<FNavigationEventRow>> ShownRows = FilteredRows;
	LimitEventRows(FilteredRows, ShownCut);

	KeepDividers(FilteredRows, DividerRows);
	VisibleEventRows.Reset();
	EngineEventRows.Reset();
	for (const TSharedPtr<FNavigationEventRow>& Row : ShownRows)
	{
		if (Row->bFoldedHistoryDivider)
		{
			continue;
		}

		(Row->Kind == ENavigationRecordKind::Polygons ? EngineEventRows : VisibleEventRows).Add(Row);
	}

	LimitEventRows(VisibleEventRows, ShownCut);
	LimitEventRows(EngineEventRows, ShownCut);

	EngineEventList->RequestListRefresh();
	EventList->RequestListRefresh();
}

void SNavigationDetails::RefreshIssuesAndSources()
{
	using namespace UE::Navigation::Rewind;
	struct FShownIssue
	{
		uint64 NavDataId = 0;
		const FString* Key = nullptr;
		const FNavigationActiveIssue* Issue = nullptr;
		FString SourceLabel;
	};
	TArray<FShownIssue> Issues;
	const double Begin = CursorState.Time - GetDefault<UNavigationRewindSettings>()->HistoryShownSeconds;
	FNavigationPathfindingViewModel& PathfindingView = Model->GetPathfindingViewModel();
	FNavigationPathfindingScope PathfindingScope;
	PathfindingScope.WorldId = WorldId;
	PathfindingScope.NavmeshObjectId = SelectedObjectId.GetMainId();
	PathfindingScope.End = CursorState.Time;
	PathfindingCounts = {};
	PathfindingScope.Begin = Begin;
	TArray<FNavigationPathfindingIssue> PathfindingIssues;
	// WorldId 0 is a query API wildcard, but an unresolved Details world must show no world-scoped evidence.
	if (WorldId != 0)
	{
		Perf::FScope PathfindPerfScope(Perf::ESlot::DetailsPathfindIssues);
		FNavigationPathfindingScope CountScope = PathfindingScope;
		CountScope.Begin = -DBL_MAX;
		PathfindingCounts = PathfindingView.CountQueries(CountScope);
		PathfindingView.ReadIssues(PathfindingScope, PathfindingIssues);
	}
	TMap<FString, FNavigationDirtySourceSummary> Sources;
	FMemory::Memzero(TileCounts);
	for (const TPair<uint64, FNavigationCursorMesh>& Mesh : CursorState.Meshes)
	{
		if (!IsSelected(Mesh.Key) || Mesh.Value.bRemoved)
		{
			continue;
		}

		const FNavigationCursorCounts Counts = Mesh.Value.CountAt(CursorState.Time, GetDefault<UNavigationRewindSettings>()->RebuiltTileHold);
		TileCounts[0] += Counts.Queued;
		TileCounts[1] += Counts.Running;
		TileCounts[2] += Counts.Rebuilt;
		for (const TPair<FString, FNavigationActiveIssue>& Entry : Mesh.Value.IssueDetails)
		{
			if (Entry.Value.Time >= Begin && Entry.Value.Time <= CursorState.Time)
			{
				Issues.Add({Mesh.Key, &Entry.Key, &Entry.Value,
					FNavigationObjectResolver::GetDisplayName(Entry.Value.SourcePath, Entry.Value.Source)});
			}
		}
		// The newest-request scans walk every tile once per source, so the Focus action runs them on click instead.
		Perf::FScope DirtyPerfScope(Perf::ESlot::DetailsDirtySources);
		for (const FNavigationDirtySourceSummary& Source : Mesh.Value.GetDirtySources(nullptr, FBox(ForceInit), CursorState.Time, Begin, false))
		{
			FNavigationDirtySourceSummary* const Existing = Sources.Find(Source.Source);
			if (!Existing)
			{
				Sources.Add(Source.Source, Source);
				continue;
			}

			// Across navmeshes, the newest request's path and bounds win; tiles of different navmeshes are distinct.
			if (Source.Totals.LastTime > Existing->Totals.LastTime)
			{
				Existing->SourcePath = Source.SourcePath;
				Existing->bSpawnedAtRuntime = Source.bSpawnedAtRuntime;
			}
			Existing->Totals.Add(Source.Totals);
			Existing->Tiles += Source.Tiles;
		}
	}

	Issues.StableSort([](const FShownIssue& Left, const FShownIssue& Right)
	{
		return Left.Issue->Time > Right.Issue->Time;
	});
	IssueCount = Issues.Num() + PathfindingIssues.Num();
	uint32 Key = HashCombineFast(GetTypeHash(Issues.Num()), GetTypeHash(Model->GetSessionGeneration()));
	Key = HashCombineFast(Key, GetTypeHash(Model->GetPathfindingViewModel().SelectionRevision));
	// Only the first 32 pathfind issues become cards, so the key covers those and the total count shown beside them.
	Key = HashCombineFast(Key, GetTypeHash(PathfindingIssues.Num()));
	for (int32 IssueIndex = 0; IssueIndex < FMath::Min(32, PathfindingIssues.Num()); ++IssueIndex)
	{
		const FNavigationPathfindingIssue& Issue = PathfindingIssues[IssueIndex];
		Key = HashCombineFast(Key, GetTypeHash(static_cast<uint8>(Issue.Rule)));
		Key = HashCombineFast(Key, GetTypeHash(Issue.DetectionTime));
		Key = HashCombineFast(Key, GetTypeHash(static_cast<uint8>(Issue.Severity)));
		for (uint64 QueryId : Issue.QueryIds)
		{
			Key = HashCombineFast(Key, GetTypeHash(QueryId));
		}
		Key = HashCombineFast(Key, GetTypeHash(Issue.Reason));
		const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		Key = HashCombineFast(Key, GetTypeHash(View.GetIssueReason(Issue).ToString()));
		const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.MakeKey(Issue.QueryIds.Last()));
		Key = HashCombineFast(Key, GetTypeHash(View.GetOwnerLabel(
			Issue.OwnerId, Query ? View.ResolveWorld(*Query) : 0).ToString()));
	}
	for (const FShownIssue& Shown : Issues)
	{
		Key = HashCombineFast(Key, GetTypeHash(Shown.NavDataId));
		Key = HashCombineFast(Key, GetTypeHash(*Shown.Key));
		Key = HashCombineFast(Key, GetTypeHash(Shown.Issue->Time));
		Key = HashCombineFast(Key, GetTypeHash(Shown.Issue->Message));
		Key = HashCombineFast(Key, GetTypeHash(Shown.Issue->Fix));
		Key = HashCombineFast(Key, GetTypeHash(Shown.Issue->SourcePath));
		Key = HashCombineFast(Key, GetTypeHash(Shown.SourceLabel));
	}

	// Rebuilding the cards on every cursor move or recorded event resets hover and click state, so only a change in the
	// shown issues rebuilds them; ages and Focus targets are read when needed.
	if (Key != IssuesKey || IssuesPanel->NumSlots() == 0)
	{
		IssuesKey = Key;
		++IssueBuilds;
		IssuesPanel->ClearChildren();
		for (const FShownIssue& Shown : Issues)
		{
			const FNavigationActiveIssue& Issue = *Shown.Issue;
			FString Message = Issue.Message;
			FString Fix = Issue.Fix;
			if (!Issue.Source.IsEmpty())
			{
				Message.ReplaceInline(*Issue.Source, *Shown.SourceLabel, ESearchCase::CaseSensitive);
				Fix.ReplaceInline(*Issue.Source, *Shown.SourceLabel, ESearchCase::CaseSensitive);
			}
			TSharedRef<SVerticalBox> Row = SNew(SVerticalBox);
			Row->AddSlot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9)).ColorAndOpacity(
						(Issue.Rule == TEXT("PersistentSource") || Issue.Rule == TEXT("GrowingQueue") || Issue.Rule == TEXT("SlowTile")) ? DetailsDirtyColor : FLinearColor::White)
					.Text(FText::FromString(FNavigationStateModel::GetIssueTitle(Issue.Rule)))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
				[
					SNew(STextBlock).ColorAndOpacity(DetailsDimColor).Text_Lambda([this, Time = Issue.Time]()
					{
						return FText::FromString(FNavigationStateModel::FormatTimeFromCursor(CursorState.Time, Time));
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					FNavigationObjectResolver::MakeSourceActions([this, NavDataId = Shown.NavDataId, IssueKey = *Shown.Key]()
					{
						FNavigationFocusTarget Target;
						const FNavigationCursorMesh* const Mesh = CursorState.Meshes.Find(NavDataId);
						if (const FNavigationActiveIssue* const Current = Mesh ? Mesh->IssueDetails.Find(IssueKey) : nullptr)
						{
							Target.Time = Current->Time;
							Target.Bounds = Mesh->GetIssueBounds(*Current);
							const FNavigationRecordedMesh* const RecordedMesh =
								Model->FindMesh(RewindDebugger::FObjectId(NavDataId));
							Target.WorldId = RecordedMesh ? RecordedMesh->WorldId : WorldId;
						}
						return Target;
					}, Issue.SourcePath, Issue.bSpawnedAtRuntime, !Issue.SourcePath.IsEmpty())
				]
			];
			Row->AddSlot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)[SNew(STextBlock).Text(FText::FromString(Message)).AutoWrapText(true)];
			if (!Fix.IsEmpty())
			{
				Row->AddSlot().AutoHeight()
				[
					SNew(STextBlock).ColorAndOpacity(DetailsDimColor).AutoWrapText(true).Text(FText::FromString(TEXT("Fix: ") + Fix))
				];
			}
			IssuesPanel->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(6.f)[Row]
			];
		}
		for (int32 Index = 0; Index < FMath::Min(32, PathfindingIssues.Num()); ++Index)
		{
			IssuesPanel->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
			[MakePathfindingIssueCard(Model.ToSharedRef(), PathfindingIssues[Index])];
		}

		if (PathfindingIssues.Num() > 32)
		{
			IssuesPanel->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text(FText::Format(
				LOCTEXT("IssueBound", "Showing 32 of {0} pathfind issues."), FText::AsNumber(PathfindingIssues.Num())))];
		}

		if (Issues.IsEmpty() && PathfindingIssues.IsEmpty())
		{
			IssuesPanel->AddSlot().AutoHeight()
			[
				SNew(STextBlock).ColorAndOpacity(DetailsDimColor).Text(LOCTEXT("NoIssues", "No active issues at this time."))
			];
		}
	}

	UpdateSourceRows(SourceRows, MoveTemp(Sources));
	SourceList->RequestListRefresh();
}

void SNavigationDetails::KeepDividers(TArray<TSharedPtr<FNavigationEventRow>>& Rows, TArray<TSharedPtr<FNavigationEventRow>>& InOutDividers)
{
	// AddDividers makes new divider rows on each refresh, and a new row pointer gets a new list widget.
	TArray<TSharedPtr<FNavigationEventRow>> Previous = MoveTemp(InOutDividers);
	InOutDividers.Reset();
	for (TSharedPtr<FNavigationEventRow>& Row : Rows)
	{
		if (Row->Kind != ENavigationRecordKind::Baseline)
		{
			continue;
		}
		if (const TSharedPtr<FNavigationEventRow>* const Same = Previous.FindByPredicate([&Row](const TSharedPtr<FNavigationEventRow>& Divider)
		{
			return Divider->SessionGeneration == Row->SessionGeneration
				&& Divider->RecordingTime == Row->RecordingTime && Divider->Message == Row->Message;
		}))
		{
			Row = *Same;
		}
		InOutDividers.Add(Row);
	}
}

void SNavigationDetails::UpdateSourceRows(TArray<TSharedPtr<FNavigationDirtySourceSummary>>& Rows,
	TMap<FString, FNavigationDirtySourceSummary>&& Sources)
{
	// Path and spawn state are fixed in a row's widgets, so only a change in them needs a new row.
	TMap<FString, TSharedPtr<FNavigationDirtySourceSummary>> Previous;
	for (const TSharedPtr<FNavigationDirtySourceSummary>& Row : Rows)
	{
		Previous.Add(Row->Source, Row);
	}
	Rows.Reset();
	for (TPair<FString, FNavigationDirtySourceSummary>& Source : Sources)
	{
		const TSharedPtr<FNavigationDirtySourceSummary>* const Same = Previous.Find(Source.Key);
		if (Same && (*Same)->SourcePath == Source.Value.SourcePath && (*Same)->bSpawnedAtRuntime == Source.Value.bSpawnedAtRuntime)
		{
			**Same = MoveTemp(Source.Value);
			Rows.Add(*Same);
			continue;
		}
		Rows.Add(MakeShared<FNavigationDirtySourceSummary>(MoveTemp(Source.Value)));
	}
	Algo::SortBy(Rows, [](const TSharedPtr<FNavigationDirtySourceSummary>& Source)
	{
		return -Source->Totals.LastTime;
	});
}

void SNavigationDetails::SelectSource(const FString& Source)
{
	if (!IsCurrentSession() || WorldId != Model->SelectedWorldId)
	{
		return;
	}

	Model->SelectedSource = Source;
	RefreshRows();
}

void SNavigationDetails::OnMeshSelected(TSharedPtr<FNavigationMeshChoice> Choice, ESelectInfo::Type SelectInfo)
{
	if (SelectInfo == ESelectInfo::Direct && (!Choice || Choice->ObjectId == Model->SelectedObjectId))
	{
		return;
	}

	if (Choice && IsCurrentSession() && Choice->SessionGeneration == Model->GetSessionGeneration()
		&& Choice->WorldId == Model->SelectedWorldId
		&& (Choice->ObjectId.GetMainId() == 0 || Model->IsMeshEligible(Choice->ObjectId.GetMainId())))
	{
		SelectedObjectId = Choice->ObjectId;
		if (SelectInfo != ESelectInfo::Direct && SelectedObjectId.GetMainId() != 0)
		{
			// The Rewind Debugger follows the dropdown; the guard keeps its track change from coming back here.
			UE::Navigation::Rewind::PickMesh(*Model, SelectedObjectId);
		}
		else
		{
			Model->SelectMesh(SelectedObjectId);
			Model->SelectedSource.Reset();
			++Model->Revision;
		}

		CachedRevision = MAX_uint64;
	}
}

void SNavigationDetails::OnFilterChanged(const FText& Text)
{
	TextFilter = Text.ToString();
	RefreshRows();
}

FNavigationEventFocus SNavigationDetails::GetEventFocus(const FNavigationEventRow& Row, const FNavigationCursorState& State)
{
	FNavigationEventFocus Focus;
	const FNavigationCursorMesh* const Mesh = State.Meshes.Find(Row.ObjectId.GetMainId());
	FNavigationStateEvent Event;
	if (!Mesh || Mesh->bRemoved || Row.Kind == ENavigationRecordKind::Baseline)
	{
		return Focus;
	}
	if (!FNavigationStateModel::DecodeRow(Row.ObjectId.GetMainId(), Row.RecordingTime, Row.Message, Event))
	{
		// A row that does not decode still carries its kind, tile, bounds and source.
		Event.Kind = Row.Kind;
		Event.Tile = Row.Tile;
		Event.Bounds = Row.Bounds;
		Event.Source = Row.Source;
	}

	// The first tile of a column that exists at the row's time; a column can hold several layers.
	const auto FindColumnTile = [Mesh, &Focus](const FIntPoint& Column)
	{
		bool bFound = false;
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
		{
			if (Tile.Key.X == Column.X && Tile.Key.Y == Column.Y
				&& (!bFound || (Tile.Key.Layer >= 0
					&& (Focus.Tile.Layer < 0 || Tile.Key.Layer < Focus.Tile.Layer))))
			{
				Focus.Tile = Tile.Key;
				bFound = true;
			}
		}
		Focus.bTile = bFound;
	};
	Focus.NavDataId = Row.ObjectId.GetMainId();
	if (Event.Kind == ENavigationRecordKind::Dirty)
	{
		const FNavigationDirtyRequest* const Request = Algo::FindByPredicate(Mesh->DirtyRequests,
			[&Row, &Event](const FNavigationDirtyRequest& Candidate)
			{
				return Candidate.Time == Row.RecordingTime && Candidate.Source == Event.Source
					&& Candidate.Bounds == Event.Bounds && (Event.DirtySequence != 0 ?
						Candidate.Sequence == Event.DirtySequence : Candidate.GetMarkedTiles() == Event.MarkedTiles);
			});
		const TArray<FIntPoint>& MarkedTiles = Request ? Request->GetMarkedTiles() : Event.MarkedTiles;
		for (const FIntPoint& Column : MarkedTiles)
		{
			FindColumnTile(Column);
			if (Focus.bTile)
			{
				break;
			}
		}
		if (!Focus.bTile && Event.Bounds.IsValid)
		{
			// The runtime sends no marked tiles for a request that marked too many; the tile under the bounds' center stands in.
			const FVector Center = Event.Bounds.GetCenter();
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
			{
				const FBox& TileBounds = Tile.Value.Bounds;
				if (TileBounds.IsValid && Center.X >= TileBounds.Min.X && Center.X <= TileBounds.Max.X
					&& Center.Y >= TileBounds.Min.Y && Center.Y <= TileBounds.Max.Y)
				{
					Focus.Tile = Tile.Key;
					Focus.bTile = true;
					break;
				}
			}
		}

		if (Request)
		{
			Focus.Bounds = Mesh->GetRequestFocusBounds(*Request);
		}
		if (!Focus.Bounds.IsValid)
		{
			Focus.Bounds = Event.Bounds;
		}
		return Focus;
	}

	if (Event.Kind == ENavigationRecordKind::Issue)
	{
		if (Event.IssueTile.IsSet())
		{
			FindColumnTile(Event.IssueTile.GetValue());
		}
		FNavigationActiveIssue Issue;
		Issue.Time = Row.RecordingTime;
		Issue.Source = Event.Source;
		Issue.Tile = Event.IssueTile;
		Focus.Bounds = Mesh->GetIssueBounds(Issue);
		return Focus;
	}
	else if (Event.Kind == ENavigationRecordKind::Tiles || Event.Kind == ENavigationRecordKind::Polygons)
	{
		Focus.Tile = Event.Tile;
		Focus.bTile = Mesh->Tiles.Contains(Event.Tile);
	}

	if (Focus.bTile)
	{
		Focus.Bounds = Mesh->GetTileFocusBounds(FIntPoint(Focus.Tile.X, Focus.Tile.Y));
	}
	return Focus;
}

void SNavigationDetails::OnEventClicked(TSharedPtr<FNavigationEventRow> Row)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Row || !Debugger || !IsCurrentSession() || Row->SessionGeneration != CachedSessionGeneration)
	{
		return;
	}

	FNavigationCursorState State;
	Model->StateModel.ReadAt(Row->RecordingTime, 1., State);
	const FNavigationEventFocus Focus = GetEventFocus(*Row, State);
	// Focus moves the cursor, and the camera too when the game does not own it; the pin follows on the overlay's next tick.
	const FNavigationRecordedMesh* const Mesh = Model->FindMesh(Row->ObjectId);
	FNavigationObjectResolver::Focus(TOptional<double>(Row->RecordingTime), Focus.Bounds, Row->WorldId ? Row->WorldId : Mesh ? Mesh->WorldId : 0);
	if (Focus.bTile)
	{
		Model->RequestPin(Focus.NavDataId, Focus.Tile);
	}
}

FString SNavigationDetails::GetEventDisplayText(const FNavigationEventRow& Row, FLinearColor* OutColor)
{
	using namespace UE::Navigation::Rewind;
	FString Message = Row.Message;
	FLinearColor KindColor = DetailsZeroColor;
	FNavigationStateEvent Event;
	if (FNavigationStateModel::DecodeRow(Row.ObjectId.GetMainId(), Row.RecordingTime, Row.Message, Event))
	{
		if (Event.Kind == ENavigationRecordKind::Dirty)
		{
			KindColor = DetailsDirtyColor;
			Message = Event.TileMarks == 1 ? FString(TEXT("Dirtied 1 tile")) : FString::Printf(TEXT("Dirtied %d tiles"), Event.TileMarks);
		}
		else if (Event.Kind == ENavigationRecordKind::Issue)
		{
			KindColor = DetailsIssueColor;
			Message = FNavigationStateModel::GetIssueTitle(Event.Rule) + (Event.bIssueRaised ? TEXT(": ") + Event.Detail : FString(TEXT(" resolved")));
		}
		else if (Event.Kind == ENavigationRecordKind::Polygons)
		{
			KindColor = DetailsPolygonColor;
		}
		else if (Event.Kind == ENavigationRecordKind::Tiles)
		{
			const FString Tile = FString::Printf(TEXT("Tile (%d, %d), layer %d"), Event.Tile.X, Event.Tile.Y, Event.Tile.Layer);
			KindColor = DetailsWaitingColor;
			switch (Event.TileState)
			{
			case ENavigationTileState::Rebuilt:
				KindColor = DetailsRebuiltColor;
				// Baseline rows and builds that started before recording have no measured duration.
				Message = Event.BuildMilliseconds >= 0. ?
					FString::Printf(TEXT("%s rebuilt in %.2f ms"), *Tile, Event.BuildMilliseconds) : Tile + TEXT(" rebuilt");
				break;
			case ENavigationTileState::Queued:
				Message = Tile + TEXT(" waiting to rebuild");
				break;
			case ENavigationTileState::Running:
				Message = Tile + TEXT(" rebuilding");
				break;
			case ENavigationTileState::Removed:
				Message = Tile + TEXT(" removed");
				break;
			default:
				Message = Tile + TEXT(" dirtied");
				break;
			}
		}
	}
	if (OutColor)
	{
		*OutColor = KindColor;
	}

	return Message;
}

TSharedRef<ITableRow> SNavigationDetails::GenerateRow(TSharedPtr<FNavigationEventRow> Row,
	const TSharedRef<STableViewBase>& Owner)
{
	using namespace UE::Navigation::Rewind;
	if (Row->Kind == ENavigationRecordKind::Baseline)
	{
		return SNew(SNavigationEventTableRow, Owner)
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder")).Padding(FMargin(6.f, 2.f)).HAlign(HAlign_Center)
			[
				SNew(STextBlock).ColorAndOpacity(DetailsDimColor).Text(FText::FromString(Row->Message))
			]
		];
	}

	FLinearColor KindColor;
	const FString Message = GetEventDisplayText(*Row, &KindColor);
	return SNew(SNavigationEventTableRow, Owner)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBox).WidthOverride(4.f)[SNew(SImage).Image(FAppStyle::GetBrush("WhiteBrush")).ColorAndOpacity(KindColor)]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 1.f)
		[
			SNew(SBox).WidthOverride(80.f)
			[
				SNew(STextBlock).ColorAndOpacity(DetailsDimColor).Text_Lambda([this, Time = Row->RecordingTime]()
				{
					return FText::FromString(FNavigationStateModel::FormatTimeFromCursor(CursorState.Time, Time));
				})
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(4.f, 1.f)
		[SNew(STextBlock).Text(FText::FromString(Message))]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 1.f)
		[
			SNew(SHyperlink).Visibility(Row->Source.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			.Text(FText::FromString(FNavigationObjectResolver::GetDisplayName(Row->SourcePath, Row->Source)))
			.ToolTipText(LOCTEXT("SourceLinkTip", "Select it in the Outliner."))
			.OnNavigate_Lambda([WeakThis = TWeakPtr<SNavigationDetails>(SharedThis(this)),
				Generation = Row->SessionGeneration, NavDataId = Row->ObjectId.GetMainId(),
				Path = Row->SourcePath, bAllowEditorFallback = !Row->bSpawnedAtRuntime]()
			{
				const TSharedPtr<SNavigationDetails> Details = WeakThis.Pin();
				if (Details && Details->IsCurrentSession() && Details->Model->GetSessionGeneration() == Generation
					&& Details->Model->IsMeshEligible(NavDataId))
				{
					FNavigationObjectResolver::Select(Path, bAllowEditorFallback);
				}
			})
		]
	];
}

TSharedRef<ITableRow> SNavigationDetails::GenerateSourceRow(TSharedPtr<FNavigationDirtySourceSummary> Source,
	const TSharedRef<STableViewBase>& Owner)
{
	using namespace UE::Navigation::Rewind;
	return SNew(SNavigationDirtySourceRow, Owner)
		.ToolTipText(Source->bSpawnedAtRuntime ? LOCTEXT("SpawnedSource", "Spawned at runtime.") : FText())
		.MakeCell([this, Source](const FName& Column) -> TSharedRef<SWidget>
		{
			if (Column == "Source")
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.f, 0.f, 6.f, 0.f)
					[
						SNew(SBox).WidthOverride(8.f).HeightOverride(8.f)
						[
							SNew(SImage).Image(FAppStyle::GetBrush("Icons.FilledCircle"))
							.ColorAndOpacity(FLinearColor(FNavigationStateModel::GetSourceColor(Source->Source)))
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(FNavigationObjectResolver::GetDisplayName(Source->SourcePath, Source->Source)))
					];
			}
			if (Column == "Times")
			{
				return SNew(STextBlock).Text_Lambda([Source]()
				{
					return FText::AsNumber(Source->Totals.Requests);
				});
			}
			if (Column == "Last")
			{
				return SNew(STextBlock).Text_Lambda([this, Source]()
				{
					return FText::FromString(FNavigationStateModel::FormatTimeFromCursor(CursorState.Time, Source->Totals.LastTime));
				});
			}
			if (Column == "Tiles")
			{
				return SNew(STextBlock).Text_Lambda([Source]()
				{
					return FText::AsNumber(Source->Tiles);
				});
			}
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SComboButton).ButtonContent()[SNew(STextBlock).Text(LOCTEXT("RelatedPathfinds", "Pathfinds"))]
					.OnGetMenuContent_Lambda([this, Source]()
					{
						return MakeDirtyPathfindingMenu(Model.ToSharedRef(),
							Source->Source, SelectedObjectId.GetMainId(), {}, CursorState.Time,
							CursorState.Time - GetDefault<UNavigationRewindSettings>()->HistoryShownSeconds, WorldId);
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					FNavigationObjectResolver::MakeSourceActions([this, Source, RecordedWorldId = WorldId]()
					{
						FNavigationFocusTarget Target;
						Target.Time = Source->Totals.LastTime;
						Target.Bounds = GetSourceFocusBounds(Source->Source);
						Target.WorldId = RecordedWorldId;
						return Target;
					}, Source->SourcePath, Source->bSpawnedAtRuntime)
				];
		});
}

FBox SNavigationDetails::GetSourceFocusBounds(const FString& Source) const
{
	const double Begin = CursorState.Time - GetDefault<UNavigationRewindSettings>()->HistoryShownSeconds;
	FBox Bounds(ForceInit);
	double NewestTime = -DBL_MAX;
	for (const TPair<uint64, FNavigationCursorMesh>& Mesh : CursorState.Meshes)
	{
		if (!IsSelected(Mesh.Key) || Mesh.Value.bRemoved)
		{
			continue;
		}

		for (const FNavigationDirtySourceSummary& Summary : Mesh.Value.GetDirtySources(nullptr, FBox(ForceInit), CursorState.Time, Begin))
		{
			if (Summary.Source == Source && Summary.Totals.LastTime > NewestTime)
			{
				NewestTime = Summary.Totals.LastTime;
				Bounds = Summary.Totals.LastBounds;
			}
		}
	}

	return Bounds;
}

FText SNavigationDetails::GetSelectionText() const
{
	if (!IsModelSessionCurrent())
	{
		return LOCTEXT("NoCurrentMesh", "All recorded navmeshes");
	}

	const FNavigationRecordedMesh* const Mesh = Model->FindMesh(SelectedObjectId);
	const FNavigationCursorMesh* const State = CursorState.Meshes.Find(SelectedObjectId.GetMainId());
	return Mesh ? FText::FromString(Mesh->Name + (State && State->bRemoved ?
		FString::Printf(TEXT(" (removed at %.3f s)"), State->RemovedTime) : FString())) : LOCTEXT("AllMeshes", "All recorded navmeshes");
}

bool SNavigationDetails::IsCompletedSession() const
{
	const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;
	return Session && Session->IsAnalysisComplete() && IsModelSessionCurrent();
}

FText SNavigationDetails::GetCompletedRecordingWord(uint64 TotalSnapshots)
{
	return TotalSnapshots > 0 ? LOCTEXT("WordRecorded", "Recorded") : LOCTEXT("WordNothingRecorded", "None");
}

FText SNavigationDetails::GetCompletedRecordingFacts(uint64 TotalSnapshots)
{
	return TotalSnapshots > 0 ?
		FText::Format(LOCTEXT("FactsRecorded", "Recorded {0} tile {0}|plural(one=snapshot,other=snapshots)."), TotalSnapshots) :
		LOCTEXT("FactsNone", "No polygons recorded.");
}

FText SNavigationDetails::GetNextRecordingText(const FNavigationPolygonControlStatus& Status)
{
	FText Next;
	switch (Status.State)
	{
		case ENavigationPolygonControlState::On:
			Next = LOCTEXT("NextOn", "polygons around each player are recorded");
			break;
		case ENavigationPolygonControlState::Armed:
			Next = LOCTEXT("NextArmed", "starts when Rewind Debugger starts recording");
			break;
		case ENavigationPolygonControlState::Off:
			Next = LOCTEXT("NextOff", "polygons are not recorded");
			break;
		case ENavigationPolygonControlState::Pending:
			Next = LOCTEXT("NextPending", "asked the game to change polygon recording");
			break;
		case ENavigationPolygonControlState::Unsupported:
			Next = LOCTEXT("NextUnsupported", "the game cannot record polygons");
			break;
		case ENavigationPolygonControlState::TimedOut:
			Next = LOCTEXT("NextTimedOut", "the game did not answer, so the state is unknown");
			break;
		case ENavigationPolygonControlState::Failed:
			Next = LOCTEXT("NextFailed", "the game did not apply the change");
			break;
		default:
			Next = Status.bDesiredEnabled ? LOCTEXT("NextArmedDesired", "starts when Rewind Debugger starts recording") :
				LOCTEXT("NextOffDesired", "polygons are not recorded");
			break;
	}

	return FText::Format(LOCTEXT("NextRecording", "Next recording: {0}."), Next);
}

FText SNavigationDetails::GetPolygonStatusWord() const
{
	if (IsCompletedSession())
	{
		return GetCompletedRecordingWord(PolygonSnapshotsTotal);
	}

	const FNavigationPolygonControlStatus Status = FNavigationRecordingControl::GetStatus();
	switch (Status.State)
	{
		case ENavigationPolygonControlState::On:
			return LOCTEXT("WordRecording", "Recording");
		case ENavigationPolygonControlState::Armed:
			return LOCTEXT("WordWaiting", "Waiting");
		case ENavigationPolygonControlState::Off:
			return LOCTEXT("WordOff", "Off");
		case ENavigationPolygonControlState::Pending:
			return LOCTEXT("WordPending", "Waiting for answer");
		case ENavigationPolygonControlState::Unsupported:
			return LOCTEXT("WordUnsupported", "Not supported");
		case ENavigationPolygonControlState::TimedOut:
			return LOCTEXT("WordTimedOut", "No answer");
		case ENavigationPolygonControlState::Failed:
			return LOCTEXT("WordFailed", "Failed");
		default:
			// Nothing was asked yet: the switch alone tells what the next recording does.
			return Status.bDesiredEnabled ? LOCTEXT("WordUnknownOn", "Waiting") : LOCTEXT("WordUnknownOff", "Off");
	}
}

FText SNavigationDetails::GetPolygonStatusSentence() const
{
	const FNavigationPolygonControlStatus Status = FNavigationRecordingControl::GetStatus();
	if (IsCompletedSession())
	{
		return GetCompletedRecordingFacts(PolygonSnapshotsTotal);
	}

	FText Sentence;
	switch (Status.State)
	{
		case ENavigationPolygonControlState::On:
			Sentence = LOCTEXT("SentenceOn", "Polygons around each player are recorded.");
			break;
		case ENavigationPolygonControlState::Armed:
			Sentence = LOCTEXT("SentenceArmed", "Starts when Rewind Debugger starts recording.");
			break;
		case ENavigationPolygonControlState::Off:
			Sentence = LOCTEXT("SentenceOff", "Polygons are not recorded.");
			break;
		case ENavigationPolygonControlState::Pending:
			Sentence = LOCTEXT("SentencePending", "Asked the game to change polygon recording.");
			break;
		case ENavigationPolygonControlState::Unsupported:
			Sentence = LOCTEXT("SentenceUnsupported", "The game cannot record polygons.");
			break;
		case ENavigationPolygonControlState::TimedOut:
			Sentence = LOCTEXT("SentenceTimedOut", "The game did not answer, so the state is unknown.");
			break;
		case ENavigationPolygonControlState::Failed:
			Sentence = Status.Reason == ENavigationPolygonRecordingReason::ApplyFailed ?
				LOCTEXT("SentenceApplyFailed", "The game did not apply the change.") :
				LOCTEXT("SentenceRejected", "The game refused the change.");
			break;
		default:
			Sentence = Status.bDesiredEnabled ? LOCTEXT("SentenceArmed", "Starts when Rewind Debugger starts recording.") :
				LOCTEXT("SentenceOff", "Polygons are not recorded.");
			break;
	}

	return FText::Format(LOCTEXT("SentenceSnapshots", "{0} {1} {1}|plural(one=snapshot,other=snapshots) up to the cursor."),
		Sentence, PolygonSnapshots);
}

int32 SNavigationDetails::GetCount(int32 Index) const
{
	return Index < UE_ARRAY_COUNT(TileCounts) ? TileCounts[Index] : IssueCount;
}

FString SNavigationDetails::GetFoldedNotice() const
{
	const uint64 NavDataId = Model->SelectedObjectId.GetMainId();
	const double Cut = FMath::Max(Model->GetEventsFoldedBefore(NavDataId), Model->StateModel.GetTrimmedBefore(NavDataId));
	return CursorState.bFolded ? FNavigationStateModel::FormatFoldedHistory(Cut) : FString();
}

#undef LOCTEXT_NAMESPACE
