// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAIAwarenessControlPanel.h"

#include "Model/AIAwarenessSelection.h"
#include "Model/AIAwarenessTimeline.h"
#include "Model/AIAwarenessViewFilter.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Templates/Function.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "ViewModels/AIAwarenessSpatialPlotViewExtender.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SAIAwarenessControlPanel"

namespace UE::AIAwarenessInsights::PanelPrivate
{
	// While a trace is analyzed the timeline changes every frame; summary and lists are rebuilt at most this often.
	constexpr double TimelineRebuildIntervalSeconds = 2.0;
	constexpr float SummaryMaxHeight = 160.0f;
	constexpr float OptionIndent = 20.0f;
	constexpr float PaneGap = 6.0f;

	TSharedRef<SWidget> MakeSectionDescription(const FText& Description)
	{
		return SNew(STextBlock)
			.Text(Description)
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground());
	}

	TSharedRef<SWidget> MakeSubheading(const FText& Text, const FText& ToolTip = FText())
	{
		return SNew(STextBlock)
			.Text(Text)
			.ToolTipText(ToolTip)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9));
	}

	TSharedRef<SWidget> MakeSectionArea(const FText& Title, const TSharedRef<SWidget>& Body)
	{
		return SNew(SExpandableArea)
			.AreaTitle(Title)
			.AreaTitleFont(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			.InitiallyCollapsed(false)
			.Padding(FMargin(6.0f, 4.0f))
			.BodyContent()
			[
				Body
			];
	}

	/** A recessed box with a header bar, so the Diagnostics panes read as separate windows rather than running together. */
	TSharedRef<SWidget> MakeFramedPane(const TAttribute<FText>& Title, const TSharedRef<SWidget>& Body)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
			.Padding(0.0f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
					.Padding(FMargin(8.0f, 5.0f))
					[
						SNew(STextBlock)
						.Text(Title)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
						.AutoWrapText(true)
					]
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				.Padding(4.0f)
				[
					Body
				]
			];
	}

	TSharedRef<SWidget> MakeOptionCheckBox(const FText& Label, const FText& ToolTip, TFunction<bool()> IsChecked, TFunction<void(bool)> SetChecked, bool bBold = false)
	{
		TSharedRef<STextBlock> LabelBlock = SNew(STextBlock).Text(Label);
		if (bBold)
		{
			LabelBlock->SetFont(FCoreStyle::GetDefaultFontStyle("Bold", 9));
		}

		return SNew(SCheckBox)
			.ToolTipText(ToolTip)
			.IsChecked_Lambda([IsChecked = MoveTemp(IsChecked)]() { return IsChecked() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([SetChecked = MoveTemp(SetChecked)](ECheckBoxState InState) { SetChecked(InState == ECheckBoxState::Checked); })
			[
				LabelBlock
			];
	}

	FText GetSourceKindLabel(const FString& Kind)
	{
		if (Kind == SourceKinds::Player)
		{
			return LOCTEXT("SourcePlayer", "Players");
		}
		if (Kind == SourceKinds::NPC)
		{
			return LOCTEXT("SourceNpc", "NPCs");
		}
		if (Kind == SourceKinds::Other)
		{
			return LOCTEXT("SourceOther", "Other");
		}
		return FText::FromString(Kind);
	}

	FText GetSourceKindToolTip(const FString& Kind)
	{
		if (Kind == SourceKinds::Player)
		{
			return LOCTEXT("SourcePlayerTooltip", "Stimuli and noises caused by human players.");
		}
		if (Kind == SourceKinds::NPC)
		{
			return LOCTEXT("SourceNpcTooltip", "Stimuli and noises caused by NPCs.");
		}
		if (Kind == SourceKinds::Other)
		{
			return LOCTEXT("SourceOtherTooltip", "Stimuli and noises from actors that are not pawns, such as projectiles.");
		}
		return FText::Format(LOCTEXT("SourceCustomTooltip", "Stimuli and noises caused by agents of kind {0}."), FText::FromString(Kind));
	}

	FText GetNoiseTagLabel(const FString& Tag)
	{
		return Tag.IsEmpty() ? LOCTEXT("NoTag", "(no tag)") : FText::FromString(Tag);
	}

	TArray<FString> GetSortedNoiseTags(const FAIAwarenessTimeline& Timeline)
	{
		TSet<FString> Tags;
		for (const FAIAwarenessNoiseRecord& Noise : Timeline.GetNoises())
		{
			Tags.Add(Noise.Tag);
		}
		// A trace can start between a noise and its delayed hearing stimulus, so a heard tag may have no noise.
		Timeline.EnumeratePerceivedInRange(TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(), [&Timeline, &Tags](const FAIAwarenessPerceivedRecord& Record)
		{
			if (Record.bSensed && Timeline.GetStimulusCategory(Record.Sense) == NameDomains::HearingCategory)
			{
				Tags.Add(Record.Tag);
			}
		});
		TArray<FString> SortedTags = Tags.Array();
		SortedTags.Sort();
		return SortedTags;
	}

	/** Categories with lost stimuli (sensed with strength 0, e.g. lost line of sight); hearing has none, it shows noises instead. */
	TSet<FString> GetCategoriesWithLostStimuli(const FAIAwarenessTimeline& Timeline)
	{
		TSet<FString> Categories;
		Timeline.EnumeratePerceivedInRange(TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(), [&Timeline, &Categories](const FAIAwarenessPerceivedRecord& Record)
		{
			if (Record.bSensed && Record.Strength <= 0.f)
			{
				Categories.Add(Timeline.GetStimulusCategory(Record.Sense));
			}
		});
		Categories.Remove(NameDomains::HearingCategory);
		return Categories;
	}

	/** Which filters exist depends on the trace; the filter widgets are rebuilt only when this changes. */
	FString MakeFilterSignature(const FAIAwarenessTimeline& Timeline, const TArray<FString>& NoiseTags, const TSet<FString>& CategoriesWithLostStimuli)
	{
		FString Signature;
		Timeline.EnumerateSourceKinds([&Signature](const FString& Kind) { Signature += TEXT("S:") + Kind + TEXT(";"); });
		Timeline.EnumerateStimulusCategories([&Signature, &CategoriesWithLostStimuli](const FString& Category)
		{
			Signature += (CategoriesWithLostStimuli.Contains(Category) ? TEXT("L:") : TEXT("C:")) + Category + TEXT(";");
		});
		Signature += Timeline.HasSharingData() ? TEXT("O:Sharing;") : TEXT("");
		for (const FString& Tag : NoiseTags)
		{
			Signature += TEXT("T:") + Tag + TEXT(";");
		}
		return Signature;
	}

	const TSharedPtr<FAIAwarenessListRow>* FindRowById(const TArray<TSharedPtr<FAIAwarenessListRow>>& Rows, uint64 Id)
	{
		return Rows.FindByPredicate([Id](const TSharedPtr<FAIAwarenessListRow>& Candidate) { return Candidate->Id == Id; });
	}

	void ResetRows(TArray<TSharedPtr<FAIAwarenessListRow>>& Rows, SListView<TSharedPtr<FAIAwarenessListRow>>& List, TArray<FAIAwarenessListRow>&& NewRows)
	{
		Rows.Reset(NewRows.Num());
		for (FAIAwarenessListRow& Row : NewRows)
		{
			Rows.Add(MakeShared<FAIAwarenessListRow>(MoveTemp(Row)));
		}
		List.RequestListRefresh();
	}

	/** Selects the row with Id, or clears the selection when there is none; returns the selected row. */
	TSharedPtr<FAIAwarenessListRow> SelectRowById(SListView<TSharedPtr<FAIAwarenessListRow>>& List, const TArray<TSharedPtr<FAIAwarenessListRow>>& Rows, uint64 Id)
	{
		if (const TSharedPtr<FAIAwarenessListRow>* Row = FindRowById(Rows, Id))
		{
			List.SetSelection(*Row, ESelectInfo::Direct);
			return *Row;
		}
		List.ClearSelection();
		return nullptr;
	}
}

void SAIAwarenessControlPanel::Construct(const FArguments& InArgs, FAIAwarenessSpatialPlotViewExtender& InExtender)
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	Extender = &InExtender;

	// Controls on top (scrollable, since the filter list grows with the trace), read-only diagnostics below; the splitter lets
	// users give either part more room. The first Tick fills them in.
	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Vertical)

		+ SSplitter::Slot()
		.Value(0.45f)
		[
			SNew(SScrollBox)

			+ SScrollBox::Slot()
			[
				MakeSectionArea(LOCTEXT("ActionsTitle", "Actions"), MakeActionsSection())
			]

			+ SScrollBox::Slot()
			[
				MakeSectionArea(LOCTEXT("FiltersTitle", "Filters"), MakeFiltersSection())
			]
		]

		+ SSplitter::Slot()
		.Value(0.55f)
		[
			MakeDiagnosticsSection()
		]
	];

	UpdateHeaderTexts();
}

TSharedRef<SWidget> SAIAwarenessControlPanel::MakeActionsSection()
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(2.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("JumpToFirstEvent", "Jump to First Awareness Event"))
			.ToolTipText(LOCTEXT("JumpToFirstEventTooltip", "Moves the Spatial timeline to the first time an NPC reacted (sensed a stimulus, changed goal, alertness or alert level)."))
			.IsEnabled_Lambda([this]() { return bHasFirstAwarenessEvent; })
			.OnClicked_Lambda([this]()
			{
				Extender->JumpToFirstAwarenessEvent();
				return FReply::Handled();
			})
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f, 4.0f, 2.0f, 0.0f)
		[
			MakeSectionDescription(LOCTEXT("ActionsHint", "Ctrl+drag the time ruler under the map to scrub. Right-click an NPC on the map to select it here."))
		];
}

TSharedRef<SWidget> SAIAwarenessControlPanel::MakeFiltersSection()
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f, 0.0f, 2.0f, 4.0f)
		[
			MakeSectionDescription(LOCTEXT("FiltersHint", "Choose what the map, the timing tracks and the details list show."))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(FiltersBox, SVerticalBox)
		];
}

TSharedRef<SWidget> SAIAwarenessControlPanel::MakeDiagnosticsSection()
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	return SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(6.0f, 4.0f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("DiagnosticsTitle", "Diagnostics"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 2.0f, 0.0f, 6.0f)
			[
				MakeSectionDescription(LOCTEXT("DiagnosticsHint", "Read-only results for this trace. Summary counts include everything, regardless of filters."))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, PaneGap)
			[
				SNew(SBox)
				.MaxDesiredHeight(SummaryMaxHeight)
				[
					MakeFramedPane(LOCTEXT("SummaryTitle", "Summary"),
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							SAssignNew(SummaryBox, SVerticalBox)
						])
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, PaneGap)
			[
				SNew(SSegmentedControl<EBrowseMode>)
				.Value_Lambda([this]() { return BrowseMode; })
				.OnValueChanged(this, &SAIAwarenessControlPanel::SetBrowseMode)
				+ SSegmentedControl<EBrowseMode>::Slot(EBrowseMode::NPCs)
				.Text(LOCTEXT("BrowseNpcs", "NPCs"))
				.ToolTip(LOCTEXT("BrowseNpcsTooltip", "List every NPC; select one to see what it sensed, what it was told, and how its alertness changed."))
				+ SSegmentedControl<EBrowseMode>::Slot(EBrowseMode::Groups)
				.Text(LOCTEXT("BrowseGroups", "Groups"))
				.ToolTip(LOCTEXT("BrowseGroupsTooltip", "List every group NPCs report threats to; select one to see which NPCs reported threats to it and who it shared them with."))
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				.PhysicalSplitterHandleSize(PaneGap)

				+ SSplitter::Slot()
				.Value(0.4f)
				[
					MakeFramedPane(MakeAttributeSP(this, &SAIAwarenessControlPanel::GetListHeaderText),
						SNew(SWidgetSwitcher)
						.WidgetIndex_Lambda([this]() { return BrowseMode == EBrowseMode::NPCs ? 0 : 1; })

						+ SWidgetSwitcher::Slot()
						[
							SAssignNew(AgentList, SListView<TSharedPtr<FAIAwarenessListRow>>)
							.ListItemsSource(&AgentRows)
							.OnGenerateRow(this, &SAIAwarenessControlPanel::GenerateListRow)
							.OnSelectionChanged(this, &SAIAwarenessControlPanel::OnAgentSelectionChanged)
							.SelectionMode(ESelectionMode::Single)
						]

						+ SWidgetSwitcher::Slot()
						[
							SAssignNew(GroupList, SListView<TSharedPtr<FAIAwarenessListRow>>)
							.ListItemsSource(&GroupRows)
							.OnGenerateRow(this, &SAIAwarenessControlPanel::GenerateListRow)
							.OnSelectionChanged(this, &SAIAwarenessControlPanel::OnGroupSelectionChanged)
							.SelectionMode(ESelectionMode::Single)
						])
				]

				+ SSplitter::Slot()
				.Value(0.6f)
				[
					MakeFramedPane(MakeAttributeSP(this, &SAIAwarenessControlPanel::GetDetailsHeaderText),
						SAssignNew(EventList, SListView<TSharedPtr<FAIAwarenessEventRow>>)
						.ListItemsSource(&EventRows)
						.OnGenerateRow(this, &SAIAwarenessControlPanel::GenerateEventRow)
						.OnMouseButtonClick(this, &SAIAwarenessControlPanel::OnEventClicked)
						.SelectionMode(ESelectionMode::Single))
				]
			]
		];
}

void SAIAwarenessControlPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Held for the whole tick: this tab can outlive the Plot View, so the session can be released while the panel is open.
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Extender->PinSession();
	if (Session.Get() != CachedSession)
	{
		CachedSession = Session.Get();
		SelectedGroupId = 0;
		LastTimelineSerial = MAX_uint32;
		NextTimelineCheckTime = 0.0;
	}

	const FAIAwarenessViewFilter* ViewFilter = Extender->GetViewFilter();
	const uint32 FilterSerial = ViewFilter ? ViewFilter->GetChangeSerial() : 0;
	if (FilterSerial != LastFilterSerial)
	{
		LastFilterSerial = FilterSerial;
		bEventRowsDirty = true;
	}

	const FAIAwarenessSelection* Selection = Extender->GetSelection();
	if (Selection && Selection->GetChangeSerial() != LastSelectionSerial)
	{
		LastSelectionSerial = Selection->GetChangeSerial();
		// A map selection can come before the throttled list has the NPC's row; show it once the row arrives.
		bShowSelectionWhenListed = !FollowSharedSelection(true) && Selection->GetSelectedAgent() != 0;
		bEventRowsDirty = true;
	}

	const bool bCheckTimeline = InCurrentTime >= NextTimelineCheckTime;
	if (!bCheckTimeline && !bEventRowsDirty)
	{
		return;
	}
	if (bCheckTimeline)
	{
		NextTimelineCheckTime = InCurrentTime + UE::AIAwarenessInsights::PanelPrivate::TimelineRebuildIntervalSeconds;
	}

	if (Session)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		Refresh(Extender->GetTimeline(), bCheckTimeline);
	}
	else
	{
		Refresh(nullptr, bCheckTimeline);
	}
}

void SAIAwarenessControlPanel::Refresh(const FAIAwarenessTimeline* Timeline, bool bCheckTimeline)
{
	const uint32 TimelineSerial = Timeline ? Timeline->GetChangeSerial() : 0;
	if (bCheckTimeline && TimelineSerial != LastTimelineSerial)
	{
		LastTimelineSerial = TimelineSerial;
		RebuildFilters(Timeline);
		RebuildSummary(Timeline);
		RebuildListRows(Timeline);
		bEventRowsDirty = true;
	}

	if (bEventRowsDirty)
	{
		RebuildEventRows(Timeline);
	}
}

void SAIAwarenessControlPanel::RebuildFilters(const FAIAwarenessTimeline* Timeline)
{
	using namespace UE::AIAwarenessInsights;
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	FAIAwarenessViewFilter* ViewFilter = Extender->GetViewFilter();
	if (!Timeline || !ViewFilter)
	{
		FiltersBox->ClearChildren();
		FiltersSignature.Reset();
		return;
	}

	const TArray<FString> NoiseTags = GetSortedNoiseTags(*Timeline);
	const TSet<FString> CategoriesWithLostStimuli = GetCategoriesWithLostStimuli(*Timeline);
	FString Signature = MakeFilterSignature(*Timeline, NoiseTags, CategoriesWithLostStimuli);
	if (FiltersSignature.IsSet() && FiltersSignature.GetValue() == Signature)
	{
		return;
	}
	FiltersSignature = MoveTemp(Signature);
	FiltersBox->ClearChildren();

	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(2.0f, 2.0f)
	[
		MakeSubheading(LOCTEXT("DisplayTitle", "Display"))
	];

	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(FMargin(OptionIndent, 0.0f, 2.0f, 6.0f))
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 6.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Linger", "Stimuli stay on the map for (s)"))
			.ToolTipText(LOCTEXT("LingerTooltip", "How long noise rings, hearing lines and sight lines stay on the map after they happen."))
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.MaxWidth(80.0f)
		[
			SNew(SSpinBox<float>)
			.MinValue(0.5f)
			.MaxValue(10.0f)
			.Delta(0.5f)
			.Value_Lambda([this]() { return Extender->GetLingerSeconds(); })
			.OnValueChanged_Lambda([this](float InValue) { Extender->SetLingerSeconds(InValue); })
		]
	];

	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(2.0f, 2.0f)
	[
		MakeSubheading(LOCTEXT("SourcesTitle", "Stimulus sources"), LOCTEXT("SourcesTooltip", "Who caused the stimulus or noise. Applies to every stimulus category."))
	];

	TSharedRef<SWrapBox> SourcesBox = SNew(SWrapBox).UseAllottedSize(true);
	bool bHasSources = false;
	Timeline->EnumerateSourceKinds([ViewFilter, &SourcesBox, &bHasSources](const FString& Kind)
	{
		bHasSources = true;
		SourcesBox->AddSlot()
		.Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
		[
			MakeOptionCheckBox(GetSourceKindLabel(Kind), GetSourceKindToolTip(Kind),
				[ViewFilter, Kind]() { return ViewFilter->IsSourceVisible(Kind); },
				[ViewFilter, Kind](bool bVisible) { ViewFilter->SetSourceVisible(Kind, bVisible); })
		];
	});

	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(FMargin(OptionIndent, 0.0f, 2.0f, 6.0f))
	[
		bHasSources ? StaticCastSharedRef<SWidget>(SourcesBox) : MakeSectionDescription(LOCTEXT("NoSources", "No stimuli in this trace yet."))
	];

	// Awareness that does not come from the NPC's own senses, so it is not a stimulus category.
	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(2.0f, 2.0f)
	[
		MakeSubheading(LOCTEXT("OtherSourcesTitle", "Other sources"), LOCTEXT("OtherSourcesTooltip", "Ways NPCs become aware of a target without sensing it themselves."))
	];

	if (Timeline->HasSharingData())
	{
		AddCategoryFilter(NameDomains::SharingCategory, LOCTEXT("Sharing", "Sharing"),
			LOCTEXT("SharingTooltip", "Show NPCs sharing awareness of a target with each other, directly or through their group, on the map, in the timing tracks and in the details list."),
			MakeSharingOptions());
	}
	else
	{
		FiltersBox->AddSlot()
		.AutoHeight()
		.Padding(FMargin(OptionIndent, 0.0f, 2.0f, 6.0f))
		[
			MakeSectionDescription(LOCTEXT("NoOtherSources", "No sharing in this trace yet."))
		];
	}

	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(2.0f, 2.0f)
	[
		MakeSubheading(LOCTEXT("CategoriesTitle", "Stimulus categories"), LOCTEXT("CategoriesTooltip", "Show or hide every stimulus of a sense. Each sense's own options are listed under it."))
	];

	Timeline->EnumerateStimulusCategories([this, &NoiseTags, &CategoriesWithLostStimuli](const FString& Category)
	{
		AddCategoryFilter(Category, FText::FromString(Category),
			FText::Format(LOCTEXT("CategoryTooltip", "Show {0} stimuli on the map, in the timing tracks and in the details list."), FText::FromString(Category)),
			MakeCategoryOptions(Category, NoiseTags, CategoriesWithLostStimuli));
	});
}

void SAIAwarenessControlPanel::AddCategoryFilter(const FString& Category, const FText& Label, const FText& ToolTip, const TSharedRef<SWidget>& Options)
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	FAIAwarenessViewFilter* ViewFilter = Extender->GetViewFilter();
	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(FMargin(OptionIndent, 2.0f, 2.0f, 0.0f))
	[
		MakeOptionCheckBox(Label, ToolTip,
			[ViewFilter, Category]() { return ViewFilter->IsCategoryVisible(Category); },
			[ViewFilter, Category](bool bVisible) { ViewFilter->SetCategoryVisible(Category, bVisible); },
			/*bBold*/ true)
	];

	FiltersBox->AddSlot()
	.AutoHeight()
	.Padding(FMargin(OptionIndent * 2.0f, 0.0f, 2.0f, 4.0f))
	[
		SNew(SBox)
		.IsEnabled_Lambda([ViewFilter, Category]() { return ViewFilter->IsCategoryVisible(Category); })
		[
			Options
		]
	];
}

TSharedRef<SWidget> SAIAwarenessControlPanel::MakeCategoryOptions(const FString& Category, const TArray<FString>& NoiseTags, const TSet<FString>& CategoriesWithLostStimuli)
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	FAIAwarenessViewFilter* ViewFilter = Extender->GetViewFilter();

	if (Category == UE::AIAwarenessInsights::NameDomains::HearingCategory)
	{
		TSharedRef<SWrapBox> TagsBox = SNew(SWrapBox).UseAllottedSize(true);
		for (const FString& NoiseTag : NoiseTags)
		{
			TagsBox->AddSlot()
			.Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
			[
				MakeOptionCheckBox(GetNoiseTagLabel(NoiseTag), FText(),
					[ViewFilter, NoiseTag]() { return ViewFilter->IsTagVisible(NoiseTag); },
					[ViewFilter, NoiseTag](bool bVisible) { ViewFilter->SetTagVisible(NoiseTag, bVisible); })
			];
		}

		return SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NoiseTags", "Noise tags"))
				.ToolTipText(LOCTEXT("NoiseTagsTooltip", "Hide noises, and the hearing they caused, by the tag the game gave them."))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 2.0f)
			[
				TagsBox
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeOptionCheckBox(LOCTEXT("PerNpcRanges", "Per-NPC hearing ranges (latest noise)"),
					LOCTEXT("PerNpcRangesTooltip", "For the most recent noise, draw every nearby NPC's own hearing range."),
					[this]() { return Extender->GetShowPerAgentRanges(); },
					[this](bool bShow) { Extender->SetShowPerAgentRanges(bShow); })
			];
	}

	if (CategoriesWithLostStimuli.Contains(Category))
	{
		return MakeOptionCheckBox(LOCTEXT("LostStimuli", "Lost-stimulus lines"),
			LOCTEXT("LostStimuliTooltip", "Draw a dashed line when an NPC loses a stimulus, such as losing sight of its target. Applies to every category."),
			[ViewFilter]() { return ViewFilter->ShouldShowLostStimuli(); },
			[ViewFilter](bool bShow) { ViewFilter->SetShowLostStimuli(bShow); });
	}

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> SAIAwarenessControlPanel::MakeSharingOptions()
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	FAIAwarenessViewFilter* ViewFilter = Extender->GetViewFilter();

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeOptionCheckBox(LOCTEXT("GroupReports", "Reports to groups"),
				LOCTEXT("GroupReportsTooltip", "Show NPCs reporting what they see to their group: a dotted line to the group on the map, and an event on the NPC."),
				[ViewFilter]() { return ViewFilter->ShouldShowGroupReports(); },
				[ViewFilter](bool bShow) { ViewFilter->SetShowGroupReports(bShow); })
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeOptionCheckBox(LOCTEXT("RejectedShares", "Rejected shares"),
				LOCTEXT("RejectedSharesTooltip", "Also show shares the receiving NPC turned down because it already knew better (it could see the target, had fresher information, ...). Most shares are rejected, so this is off by default."),
				[ViewFilter]() { return ViewFilter->ShouldShowRejectedShares(); },
				[ViewFilter](bool bShow) { ViewFilter->SetShowRejectedShares(bShow); })
		];
}

void SAIAwarenessControlPanel::RebuildSummary(const FAIAwarenessTimeline* Timeline)
{
	using namespace UE::AIAwarenessInsights;
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	SummaryBox->ClearChildren();
	bHasFirstAwarenessEvent = Timeline && Timeline->GetFirstAwarenessEventTime().IsSet();
	if (!Timeline)
	{
		return;
	}

	const FAIAwarenessSummary Summary = Timeline->ComputeSummary();
	auto AddRow = [this](const FText& Label, const FText& Value)
	{
		SummaryBox->AddSlot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(0.55f)
			[
				SNew(STextBlock)
				.Text(Label)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]

			+ SHorizontalBox::Slot()
			.FillWidth(0.45f)
			[
				SNew(STextBlock)
				.Text(Value)
				.AutoWrapText(true)
			]
		];
	};

	AddRow(LOCTEXT("SummaryNoises", "Noises"),
		FText::Format(LOCTEXT("SummaryNoisesValue", "{0} (heard by an NPC: {1})"), FText::AsNumber(Summary.NoiseCount), FText::AsNumber(Summary.HeardNoiseCount)));

	TArray<FString> Categories;
	Summary.StimulusCountByCategory.GetKeys(Categories);
	Categories.Sort();
	for (const FString& Category : Categories)
	{
		AddRow(FText::Format(LOCTEXT("SummaryCategoryStimuli", "{0} stimuli"), FText::FromString(Category)), FText::AsNumber(Summary.StimulusCountByCategory.FindRef(Category)));
	}
	AddRow(LOCTEXT("SummaryIgnored", "Ignored (not the NPC's goal)"), FText::AsNumber(Summary.IgnoredNonGoalCount));

	TArray<uint8> Levels;
	Summary.AgentsPeakingAtLevel.GetKeys(Levels);
	Levels.Sort([Timeline](uint8 A, uint8 B) { return Timeline->GetOrder(NameDomains::AlertLevel, A) < Timeline->GetOrder(NameDomains::AlertLevel, B); });
	uint8 MaxLevel = 0;
	for (const uint8 Level : Levels)
	{
		AddRow(FText::Format(LOCTEXT("SummaryPeakingAt", "NPCs peaking at {0}"), FText::FromString(Timeline->GetName(NameDomains::AlertLevel, Level))),
			FText::AsNumber(Summary.AgentsPeakingAtLevel.FindRef(Level)));
		MaxLevel = Level;
	}

	if (Summary.FirstStimulusToFirstMaxLevelSeconds.IsSet())
	{
		FNumberFormattingOptions OneDecimal;
		OneDecimal.SetMinimumFractionalDigits(1).SetMaximumFractionalDigits(1);
		AddRow(FText::Format(LOCTEXT("SummaryFirstStimulusTo", "First stimulus -> {0}"), FText::FromString(Timeline->GetName(NameDomains::AlertLevel, MaxLevel))),
			FText::Format(LOCTEXT("SummarySeconds", "{0} s"), FText::AsNumber(Summary.FirstStimulusToFirstMaxLevelSeconds.GetValue(), &OneDecimal)));
	}

	TArray<FText> EscalatingTags;
	for (const TPair<FString, int32>& Pair : Summary.TopEscalatingTags)
	{
		EscalatingTags.Add(FText::Format(LOCTEXT("SummaryTagCount", "{0} ({1})"), GetNoiseTagLabel(Pair.Key), FText::AsNumber(Pair.Value)));
	}
	AddRow(LOCTEXT("SummaryEscalatingTags", "Noise tags that escalated NPCs"),
		EscalatingTags.IsEmpty() ? LOCTEXT("SummaryNoTags", "none") : FText::Join(LOCTEXT("SummaryListSeparator", ", "), EscalatingTags));

	if (Summary.AcceptedShareCount + Summary.RejectedShareCount > 0)
	{
		AddRow(LOCTEXT("SummaryShares", "Shares (accepted / rejected)"),
			FText::Format(LOCTEXT("SummarySharesValue", "{0} / {1}"), FText::AsNumber(Summary.AcceptedShareCount), FText::AsNumber(Summary.RejectedShareCount)));
		AddRow(LOCTEXT("SummaryToldFirst", "NPCs told before they sensed it"), FText::AsNumber(Summary.AgentsAwareThroughSharingFirst));
	}
}

void SAIAwarenessControlPanel::RebuildListRows(const FAIAwarenessTimeline* Timeline)
{
	using namespace UE::AIAwarenessInsights;
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	ResetRows(AgentRows, *AgentList, Timeline ? BuildAgentRows(*Timeline) : TArray<FAIAwarenessListRow>());
	ResetRows(GroupRows, *GroupList, Timeline ? BuildGroupRows(*Timeline) : TArray<FAIAwarenessListRow>());

	// The rows are new objects, so the lists lost their selection.
	if (FollowSharedSelection(bShowSelectionWhenListed))
	{
		bShowSelectionWhenListed = false;
	}
	SelectRowById(*GroupList, GroupRows, SelectedGroupId);
}

void SAIAwarenessControlPanel::RebuildEventRows(const FAIAwarenessTimeline* Timeline)
{
	bEventRowsDirty = false;
	EventRows.Reset();

	const FAIAwarenessSelection* Selection = Extender->GetSelection();
	const FAIAwarenessViewFilter* ViewFilter = Extender->GetViewFilter();
	const uint64 SelectedId = BrowseMode == EBrowseMode::NPCs ? (Selection ? Selection->GetSelectedAgent() : 0) : SelectedGroupId;
	if (Timeline && ViewFilter && SelectedId != 0)
	{
		TArray<FAIAwarenessEventRow> Rows = BrowseMode == EBrowseMode::NPCs
			? UE::AIAwarenessInsights::BuildEventRows(*Timeline, SelectedId, *ViewFilter)
			: UE::AIAwarenessInsights::BuildGroupEventRows(*Timeline, SelectedId, *ViewFilter);
		for (FAIAwarenessEventRow& Row : Rows)
		{
			EventRows.Add(MakeShared<FAIAwarenessEventRow>(MoveTemp(Row)));
		}
	}
	EventList->RequestListRefresh();
	UpdateHeaderTexts();
}

void SAIAwarenessControlPanel::UpdateHeaderTexts()
{
	using namespace UE::AIAwarenessInsights::PanelPrivate;

	if (BrowseMode == EBrowseMode::Groups)
	{
		ListHeaderText = FText::Format(LOCTEXT("GroupListHeader", "Groups ({0})  -  select one to see its threat memory and sharing"), GroupRows.Num());
		const TSharedPtr<FAIAwarenessListRow>* Row = FindRowById(GroupRows, SelectedGroupId);
		if (SelectedGroupId == 0)
		{
			DetailsHeaderText = LOCTEXT("GroupDetailsNoSelection", "Group details (select a group above)");
		}
		else
		{
			DetailsHeaderText = Row ? FText::Format(LOCTEXT("GroupDetails", "Group details: {0}  (click an event to jump the map to it)"), FText::FromString((*Row)->Text))
				: LOCTEXT("GroupDetailsMissing", "Group details");
		}
		return;
	}

	ListHeaderText = FText::Format(LOCTEXT("NpcListHeader", "NPCs ({0})  -  select one, or right-click one on the map"), AgentRows.Num());
	const FAIAwarenessSelection* Selection = Extender->GetSelection();
	const TSharedPtr<FAIAwarenessListRow>* Row = FindRowById(AgentRows, Selection ? Selection->GetSelectedAgent() : 0);
	DetailsHeaderText = Row ? FText::Format(LOCTEXT("NpcDetails", "NPC details: {0}  (click an event to jump the map to it)"), FText::FromString((*Row)->Text))
		: LOCTEXT("NpcDetailsNoSelection", "NPC details (select an NPC above, or right-click one on the map)");
}

bool SAIAwarenessControlPanel::FollowSharedSelection(bool bShowRow)
{
	const FAIAwarenessSelection* Selection = Extender->GetSelection();
	const TSharedPtr<FAIAwarenessListRow> Row = UE::AIAwarenessInsights::PanelPrivate::SelectRowById(*AgentList, AgentRows, Selection ? Selection->GetSelectedAgent() : 0);

	// Only a new selection moves the list; a list rebuild must not fight the user's scrolling.
	if (bShowRow && Row)
	{
		BrowseMode = EBrowseMode::NPCs;
		AgentList->RequestScrollIntoView(Row);
	}
	return Row.IsValid();
}

void SAIAwarenessControlPanel::SetBrowseMode(EBrowseMode InMode)
{
	bShowSelectionWhenListed = false;
	if (BrowseMode != InMode)
	{
		BrowseMode = InMode;
		bEventRowsDirty = true;
	}
}

TSharedRef<ITableRow> SAIAwarenessControlPanel::GenerateListRow(TSharedPtr<FAIAwarenessListRow> InRow, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FAIAwarenessListRow>>, OwnerTable)
	[
		SNew(STextBlock)
		.Text(FText::FromString(InRow->Text))
		.ColorAndOpacity(FSlateColor(InRow->Color))
	];
}

TSharedRef<ITableRow> SAIAwarenessControlPanel::GenerateEventRow(TSharedPtr<FAIAwarenessEventRow> InRow, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FAIAwarenessEventRow>>, OwnerTable)
	.ToolTipText(LOCTEXT("EventRowTooltip", "Click to move the map to the moment this happened."))
	[
		SNew(STextBlock)
		.Text(FText::FromString(InRow->Text))
		.ColorAndOpacity(FSlateColor(InRow->Color))
	];
}

void SAIAwarenessControlPanel::OnAgentSelectionChanged(TSharedPtr<FAIAwarenessListRow> InRow, ESelectInfo::Type SelectInfo)
{
	FAIAwarenessSelection* Selection = Extender->GetSelection();
	if (!Selection || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	Selection->SetSelectedAgent(InRow.IsValid() ? InRow->Id : 0);
	LastSelectionSerial = Selection->GetChangeSerial();
	bShowSelectionWhenListed = false;
	bEventRowsDirty = true;
}

void SAIAwarenessControlPanel::OnGroupSelectionChanged(TSharedPtr<FAIAwarenessListRow> InRow, ESelectInfo::Type SelectInfo)
{
	if (SelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	SelectedGroupId = InRow.IsValid() ? InRow->Id : 0;
	bEventRowsDirty = true;
}

void SAIAwarenessControlPanel::OnEventClicked(TSharedPtr<FAIAwarenessEventRow> InRow)
{
	if (InRow.IsValid())
	{
		Extender->JumpToTime(InRow->Time);
	}
}

#undef LOCTEXT_NAMESPACE
