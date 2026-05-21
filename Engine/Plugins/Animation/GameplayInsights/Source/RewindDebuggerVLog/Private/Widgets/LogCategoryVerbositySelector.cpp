// Copyright Epic Games, Inc. All Rights Reserved.

#include "LogCategoryVerbositySelector.h"

#include "Common/ProviderLock.h"
#include "Components/VerticalBox.h"
#include "DebugDrawCVarNames.h"
#include "Editor.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IRewindDebugger.h"
#include "ISettingsModule.h"
#include "IVisualLoggerProvider.h"
#include "LevelEditorViewport.h"
#include "Modules/ModuleManager.h"
#include "RemoteSessionsManager.h"
#include "RewindDebuggerEngineEditorBridge.h"
#include "RewindDebuggerVLogRuntimeTypes.h"
#include "RewindDebuggerVLogSettings.h"
#include "SessionInfo.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Textures/SlateIcon.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Types/SlateEnums.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerCategoryFilter.h"
#include "VisualLogger/VisualLoggerSettings.h"
#include "VisualLogger/VisualLoggerUserSettings.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "RewindDebuggerVLog"

namespace UE::RewindDebugger
{

namespace LogCategoryFilterLayout
{
	// Recording / Display columns grew from their text-only sizes (155 / 179) to fit a verbosity
	// dropdown menu plus the bulk enable / disable buttons inline in the column header.
	constexpr float RecordingColumnWidth = 220.f;
	// Label columns are narrower now that the per-column [+]/[-] bulk pair has been replaced
	// by a single tri-state header toggle on the icon (SCheckBox using the TransparentCheckBox style,
	// with a tinted icon + colored underline bar driving the visual tri-state encoding).
	constexpr float RecordingLabelColumnWidth = 64.f;
	constexpr float DisplayColumnWidth = 220.f;
	constexpr float DisplayLabelColumnWidth = 64.f;

	constexpr float TriStateUnderlineHeight = 2.f;
	constexpr float TriStateUnderlineWidth = 18.f;
	constexpr float ScrollbarAllowance = 18.f;

	constexpr float HeaderIconSize = 16.f;
	constexpr float HeaderButtonSize = 22.f;
}

namespace ColumnIds
{
	static const FName Category("Category");
	static const FName Recording("Recording");
	static const FName RecordingLabel("RecordingLabel");
	static const FName Display("Display");
	static const FName DisplayLabel("DisplayLabel");
}

namespace LogCategoryFilterSettings
{
	// Apply a setting change synchronously: mutate the property, persist to the per-user .ini, and push
	// the new value into its backing CVar via ApplyCVars (when the settings type has one).
	// Templated on the owning settings class so the same helper drives both the RewindDebuggerVLog-owned
	// toggles (e.g. bSelectedObjectsOnly, no CVar mirror) and the DebugDraw-owned toggles which mirror
	// to UE.DebugDraw.* CVars and need ApplyCVars to push the new value.
	template <typename TSettings, typename TValue>
	void WriteSetting(TValue TSettings::* Member, TValue NewValue)
	{
		TNotNull<TSettings*> Settings = TSettings::Get();
		Settings->*Member = NewValue;
		Settings->SaveConfig();
		if constexpr (requires { Settings->ApplyCVars(); })
		{
			Settings->ApplyCVars();
		}
	}
}

FVLogExtensionSessionData* GetVLogExtensionData()
{
#if WITH_TRACE_BASED_DEBUGGERS
	using namespace UE::TraceBasedDebuggers;
	if (const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
		const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger->GetSelectedDebugSessionInfo();
		if (SessionInfo && RemoteSessionsManager)
		{
			FVLogExtensionSessionData* DebuggerData = SessionInfo->GetDebuggerData<FVLogExtensionSessionData>();

			// Create if missing
			if (DebuggerData == nullptr)
			{
				SessionInfo->SetDebuggerData(FVLogExtensionSessionData{});
				DebuggerData = SessionInfo->GetDebuggerData<FVLogExtensionSessionData>();
			}
			return DebuggerData;
		}
	}
#endif // WITH_TRACE_BASED_DEBUGGERS

	return nullptr;
}

#if WITH_TRACE_BASED_DEBUGGERS
/**
 * Resolve the currently selected RewindDebugger remote session, if any.
 * Returns true and fills both arguments when a valid session is connected; returns false otherwise
 * (the caller should treat the operation as a no-op). Used by every method that fans out
 * FVisualLoggerPerCategoryFilterCommandMessage instances so the boilerplate lives in one place.
 */
bool GetActiveRemoteSession(
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>& OutSessionsManager,
	TSharedPtr<TraceBasedDebuggers::FSessionInfo>& OutSessionInfo)
{
	OutSessionsManager.Reset();
	OutSessionInfo.Reset();

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (RewindDebugger == nullptr)
	{
		return false;
	}

	OutSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	OutSessionInfo = RewindDebugger->GetSelectedDebugSessionInfo();
	return OutSessionInfo.IsValid() && OutSessionsManager.IsValid();
}
#endif // WITH_TRACE_BASED_DEBUGGERS

namespace TriState
{
	/**
	 * Aggregate Predicate(Item->CategoryName) across the rows in InFilteredItems into a single ECategoryGroupState.
	 * An empty filtered list reports AllOff to avoid surfacing a Mixed state that the user cannot resolve.
	 */
	template <typename TPredicate>
	ECategoryGroupState Compute(const TArray<TSharedPtr<FLogCategoryFilterRow>>& InFilteredItems, TPredicate&& Predicate)
	{
		bool bAnyOn = false;
		bool bAnyOff = false;
		for (const TSharedPtr<FLogCategoryFilterRow>& Item : InFilteredItems)
		{
			if (!Item)
			{
				continue;
			}
			if (Predicate(Item->CategoryName))
			{
				bAnyOn = true;
			}
			else
			{
				bAnyOff = true;
			}
			if (bAnyOn && bAnyOff)
			{
				return ECategoryGroupState::Mixed;
			}
		}
		return bAnyOn ? ECategoryGroupState::AllOn : ECategoryGroupState::AllOff;
	}

	ECheckBoxState ToCheckBoxState(const ECategoryGroupState State)
	{
		switch (State)
		{
			case ECategoryGroupState::AllOn:  return ECheckBoxState::Checked;
			case ECategoryGroupState::AllOff: return ECheckBoxState::Unchecked;
			case ECategoryGroupState::Mixed:
			default:                          return ECheckBoxState::Undetermined;
		}
	}

	/** Underline-bar color: green / amber / dim-gray for All on / Mixed / All off. */
	FLinearColor GetUnderlineColor(const ECategoryGroupState State)
	{
		switch (State)
		{
			case ECategoryGroupState::AllOn:  return FLinearColor(0.20f, 0.85f, 0.20f, 1.0f);
			case ECategoryGroupState::Mixed:  return FLinearColor(1.00f, 0.70f, 0.00f, 1.0f);
			case ECategoryGroupState::AllOff:
			default:                          return FLinearColor(0.40f, 0.40f, 0.40f, 0.6f);
		}
	}

	/** Icon-tint opacity: full / 0.6 / 0.3 for All on / Mixed / All off. */
	float GetIconOpacity(const ECategoryGroupState State)
	{
		switch (State)
		{
			case ECategoryGroupState::AllOn:  return 1.0f;
			case ECategoryGroupState::Mixed:  return 0.6f;
			case ECategoryGroupState::AllOff:
			default:                          return 0.3f;
		}
	}
} // namespace TriState

FText GetVerbosityAsText(const ELogVerbosity::Type InVerbosity)
{
	if (InVerbosity == UnknownVerbosity)
	{
		return LOCTEXT("UnknownVerbosity", "(unknown)");
	}

	// We reuse NoLogging to mean "category off". The logging system itself never uses it as a verbosity.
	if (InVerbosity == ELogVerbosity::NoLogging)
	{
		return LOCTEXT("NoneVerbosity", "None");
	}

	return FText::FromString(ToString(InVerbosity));
}

FSlateFontInfo GetVerbosityFont(const ELogVerbosity::Type InVerbosity)
{
	if (InVerbosity == UnknownVerbosity)
	{
		return FAppStyle::GetFontStyle("NormalFontItalic");
	}

	return FAppStyle::GetFontStyle("BoldFont");
}

FSlateColor GetVerbosityColor(const ELogVerbosity::Type InVerbosity)
{
	// Using same colors as Unreal Insights (see FTimeMarkerTrackBuilder::GetColorByVerbosity)
	static FLinearColor Colors[] =
	{
		FLinearColor(0.0f, 0.0f, 0.0f, 1.0f), // NoLogging
		FLinearColor(1.0f, 0.0f, 0.0f, 1.0f), // Fatal
		FLinearColor(1.0f, 0.1f, 0.1f, 1.0f), // Error
		FLinearColor(0.7f, 0.5f, 0.0f, 1.0f), // Warning
		FLinearColor(0.0f, 0.7f, 0.0f, 1.0f), // Display
		FLinearColor(0.0f, 0.7f, 1.0f, 1.0f), // Log
		FLinearColor(0.7f, 0.7f, 0.7f, 1.0f), // Verbose
		FLinearColor(1.0f, 1.0f, 1.0f, 1.0f), // VeryVerbose
	};

	// Special case that represents verbosity levels waiting for the response message
	// or for categories that couldn't be found by the remote process
	static FLinearColor UnknownVerbosityColor(0.3f, 0.3f, 0.3f, 1.0f);
	if (InVerbosity == UnknownVerbosity)
	{
		return UnknownVerbosityColor;
	}

	static_assert(sizeof(Colors) / sizeof(FLinearColor) == static_cast<int>(ELogVerbosity::Type::NumVerbosity), "ELogVerbosity::Type has changed!?");
	return Colors[InVerbosity & ELogVerbosity::VerbosityMask];
}

void SLogCategoryFilter::Construct(const FArguments& InArgs)
{
	// Fatal is omitted from the user-facing combo (it is not a meaningful pick for a debug filter).
	// NoLogging is the internal "off" sentinel: the cell's IsChecked binding maps it to an unchecked
	// row, and the verbosity setter clears the ShouldRecord/ShouldRender bit when the new verbosity is NoLogging.
	VerbosityOptions =
	{
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Error),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Warning),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Display),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Log),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Verbose),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::VeryVerbose),
	};

	ChildSlot
	[
		BuildContent()
	];
}

void SLogCategoryFilter::OnSearchTextChanged(const FText& InText)
{
	SearchText = InText;
	FilteredCategories.Empty(AllCategories.Num());

	if (SearchText.IsEmpty())
	{
		FilteredCategories = AllCategories;
	}
	else
	{
		// Case-insensitive substring match: users expect typing "ainavigation" to find "LogAINavigation".
		const FString SearchString = SearchText.ToString();
		for (const TSharedPtr<FLogCategoryFilterRow>& Item : AllCategories)
		{
			if (Item->CategoryName.ToString().Contains(SearchString, ESearchCase::IgnoreCase))
			{
				FilteredCategories.Add(Item);
			}
		}
	}

	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

void SLogCategoryFilter::MeasureCategoryColumnWidth()
{
	constexpr float CategoryCellPadding = 40.f;
	constexpr float MinCategoryWidth = 120.f;

	const FSlateFontInfo NormalFont = FAppStyle::GetFontStyle("NormalFont");
	float MaxWidth = MinCategoryWidth;

	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	auto MeasureCategory = [&MaxWidth, &FontMeasure, &NormalFont](const FName& Category)
	{
		const FVector2D TextSize(FontMeasure->Measure(Category.ToString(), NormalFont));
		MaxWidth = FMath::Max(MaxWidth, static_cast<float>(TextSize.X));
	};

	// Settings-seeded categories: pre-configured rows that may not yet appear in the analysis
	// session (e.g. before recording starts, or for categories that fire only at specific in-game events).
	// Mirrors the seeding step in RefreshCategoryList so the column is sized for every name that may end
	// up in the list, not just the trace-discovered ones. All three settings maps are walked.
	const UVisualLoggerUserSettings* UserSettings = GetDefault<UVisualLoggerUserSettings>();
	const UVisualLoggerSettings* ProjectSettings = GetDefault<UVisualLoggerSettings>();
	for (const TPair<FName, FVisualLoggerCategoryDisplayState>& Pair : UserSettings->DisplayCategoryStates)
	{
		MeasureCategory(Pair.Key);
	}
	for (const TPair<FName, FVisualLoggerCategoryRecordingState>& Pair : UserSettings->RecordingCategoryStates)
	{
		MeasureCategory(Pair.Key);
	}
	if (ProjectSettings != nullptr)
	{
		for (const TPair<FName, FVisualLoggerCategoryRecordingState>& Pair : ProjectSettings->DefaultRecordingStates)
		{
			MeasureCategory(Pair.Key);
		}
	}

	// Trace-discovered categories.
	if (const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		if (const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession())
		{
			if (const IVisualLoggerProvider* VisualLoggerProvider = Session->ReadProvider<IVisualLoggerProvider>("VisualLoggerProvider"))
			{
				TraceServices::FProviderReadScopeLock ProviderReadScope(*VisualLoggerProvider);
				VisualLoggerProvider->EnumerateCategories(MeasureCategory);
			}
		}
	}

	// Never shrink.
	CategoryColumnWidth = FMath::Max(CategoryColumnWidth, MaxWidth + CategoryCellPadding);
}

FOptionalSize SLogCategoryFilter::GetTotalWidth() const
{
	using namespace LogCategoryFilterLayout;
	// The Recording side collapses entirely when the primary toggle is off; the Display side is always shown
	// so its column widths are always counted.
	const float RecordingWidth = bUsingVerbosityFilterWhenRecording ? (RecordingColumnWidth + RecordingLabelColumnWidth) : 0.f;
	// DisplayLabelColumnWidth omitted: the column is not added to the header today (see BuildHeaderRow).
	const float ColumnsWidth = CategoryColumnWidth + RecordingWidth + DisplayColumnWidth + ScrollbarAllowance;

	// Floor that covers the primary-toggle row (search box, "Use recording filters", "Use display filters",
	// "Selected Objects Only", scalability button). When the recording column is hidden the column sum
	// alone drops below the toolbar's natural width, which would otherwise leave the toolbar's right-most
	// items clipped by the parent menu window. The floor guarantees the menu opens wide enough for the
	// toolbar regardless of recording-column visibility.
	constexpr float ToolbarMinimumWidth = 620.f;
	return FOptionalSize(FMath::Max(ColumnsWidth, ToolbarMinimumWidth));
}

TSharedRef<SWidget> SLogCategoryFilter::BuildContent()
{
	MeasureCategoryColumnWidth();

	HeaderRowStyle = FAppStyle::Get().GetWidgetStyle<FHeaderRowStyle>("TableView.Header");
	HeaderRowStyle.BackgroundBrush = HeaderRowStyle.ColumnStyle.NormalBrush;
	HeaderRowStyle.SplitterHandleSize = 0.f;
	HeaderRowStyle.HorizontalSeparatorBrush = FSlateNoResource();
	HeaderRowStyle.HorizontalSeparatorThickness = 0.f;

	RowStyle = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("ComboBox.Row");
	RowStyle.SetEvenRowBackgroundBrush(HeaderRowStyle.ColumnStyle.NormalBrush);
	RowStyle.SetOddRowBackgroundBrush(HeaderRowStyle.ColumnStyle.NormalBrush);

	BuildHeaderRow();
	BuildSwitcher();

	RefreshCategoryList();
	HeaderRow->SetShowGeneratedColumn(ColumnIds::Recording, bUsingVerbosityFilterWhenRecording);
	HeaderRow->SetShowGeneratedColumn(ColumnIds::RecordingLabel, bUsingVerbosityFilterWhenRecording);

	return SNew(SBox)
	.WidthOverride(MakeAttributeSP(this, &SLogCategoryFilter::GetTotalWidth))
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(SearchBox, SSearchBox)
			.OnTextChanged(this, &SLogCategoryFilter::OnSearchTextChanged)
			.InitialText(SearchText)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SImage).Image(FAppStyle::GetBrush("Menu.Separator"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			Switcher.ToSharedRef()
		]
	];
}

void SLogCategoryFilter::BuildHeaderRow()
{
	using namespace LogCategoryFilterLayout;

	const FSlateFontInfo BoldFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	// Build a bulk-apply verbosity SComboButton: the dropdown menu lists every user-selectable verbosity (Error..VeryVerbose) and invokes OnPick(verb) on selection.
	// Used in the Recording and Display column headers to push a single verbosity into every filtered row.
	//
	// Menu close semantics: FMenuBuilder is constructed with bShouldCloseWindowAfterMenuSelection=false.
	// The default (true) calls FSlateApplication::DismissAllMenus() after an entry fires,
	// which walks the entire menu stack and would dismiss the parent ToolMenu (the Categories popup that owns this widget).
	// We instead close just the SComboButton's own popup via SetIsOpen(false) on a captured TWeakPtr, leaving the parent menu open so the user can keep adjusting filters.
	auto MakeBulkVerbosityMenuButton = [this, BoldFont](const FText& InTooltipText, TFunction<void(ELogVerbosity::Type)> OnPick) -> TSharedRef<SWidget>
	{
		// Use the same SComboBox<TSharedPtr<ELogVerbosity::Type>> widget as the per-row verbosity picker (see MakeVerbosityCell) so the header dropdown and the row dropdowns render with identical padding, height, and SBorder envelope.
		// The chosen-item content stays "Apply..." regardless of which verbosity the user picked because this is an action-menu (we never display the previous selection here).
		// ButtonContent wrapped in SHorizontalBox+FillWidth so the combo expands to fill its column slot rather than auto-shrinking to the static "Apply..." text width - keeps the header combo and the row combos visually the same size even though their inner text differs.
		return SNew(SComboBox<TSharedPtr<ELogVerbosity::Type>>)
		.ToolTipText(InTooltipText)
		.OptionsSource(&VerbosityOptions)
		.OnGenerateWidget_Lambda([](TSharedPtr<ELogVerbosity::Type> InOption)
		{
			return SNew(STextBlock)
				.Text(GetVerbosityAsText(*InOption))
				.ColorAndOpacity(GetVerbosityColor(*InOption))
				.Font(GetVerbosityFont(*InOption));
		})
		.OnSelectionChanged_Lambda([OnPick = MoveTemp(OnPick)](TSharedPtr<ELogVerbosity::Type> InNewValue, ESelectInfo::Type)
		{
			if (InNewValue)
			{
				OnPick(*InNewValue);
			}
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("BulkApplyVerbosityLabel", "Apply..."))
				.Font(BoldFont)
			]
		];
	};

	// Header toggle: stacked [icon] + [colored underline bar] inside an SCheckBox.
	// The icon's opacity and the underline's color follow the tri-state for redundant visual encoding
	// (color alone would be poor for color-blind users; opacity supplements it).
	auto MakeToggle = [this](
		const FSlateBrush* IconBrush,
		const FText& InTooltipText,
		TFunction<ECategoryGroupState()> StateGetter,
		TFunction<void(bool)> Setter) -> TSharedRef<SWidget>
		{
			return SNew(SCheckBox)
				.Style(FAppStyle::Get(), "TransparentCheckBox")
				.Padding(FMargin(2.f, 1.f))
				.ToolTipText(InTooltipText)
				.IsChecked_Lambda([StateGetter]()
					{
						return TriState::ToCheckBoxState(StateGetter());
					})
				.OnCheckStateChanged(FOnCheckStateChanged::CreateSPLambda(this, [StateGetter, Setter](ECheckBoxState)
					{
						Setter(StateGetter() != ECategoryGroupState::AllOn);
					}))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					[
						SNew(SBox)
						.WidthOverride(HeaderIconSize)
						.HeightOverride(HeaderIconSize)
						[
							SNew(SImage)
							.Image(IconBrush)
							.ColorAndOpacity_Lambda([StateGetter]()
								{
									return FSlateColor(FLinearColor(1.f, 1.f, 1.f, TriState::GetIconOpacity(StateGetter())));
								})
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(FMargin(0.f, 1.f, 0.f, 0.f))
					[
						SNew(SBox)
						.WidthOverride(TriStateUnderlineWidth)
						.HeightOverride(TriStateUnderlineHeight)
						[
							SNew(SImage)
							.Image(FAppStyle::GetBrush("WhiteBrush"))
							.ColorAndOpacity_Lambda([StateGetter]()
								{
									return FSlateColor(TriState::GetUnderlineColor(StateGetter()));
								})
						]
					]
				];
		};

	SAssignNew(HeaderRow, SHeaderRow)
	.Style(&HeaderRowStyle)

	+ SHeaderRow::Column(ColumnIds::Category)
	// ManualWidth + SizeMode::Manual is the only column-width path SHeaderRow exposes that accepts a TAttribute<float> rather than a raw TOptional<float>; the attribute is re-read on every ArrangeChildren pass.
	// MeasureCategoryColumnWidth bumps CategoryColumnWidth as new categories are discovered; an Invalidate(EInvalidateWidgetReason::Layout) on the header row triggers the relayout that picks up the new value.
	// Manual size mode normally lets the user drag a splitter handle to resize the column - we set HeaderRowStyle.SplitterHandleSize = 0.f earlier
	// so the handle has no hit area; the column is effectively non-resizable from the user's perspective.
	.ManualWidth(TAttribute<float>::CreateLambda([this]() { return CategoryColumnWidth; }))
	// Padding aligned with the row outer Padding(5, 2) declared on SMultiColumnTableRow below; matches the +5 px x-offset of row text so the header "Category" word lines up with each row's category name.
	.HeaderContentPadding(FMargin(5.f, 5.f))
	[
		SNew(STextBlock)
		.Text(LOCTEXT("CategoryColumnLabel", "Category"))
		.Font(BoldFont)
	]

	// Recording column - in the icon slot, plus the bulk verbosity dropdown next to it.
	// Padding intentionally zero on both inner slots: the row cell's content uses the same MakeVerbosityCell layout
	// (toggle in a 22-wide centered SBox + FillWidth combo with no inter-slot gap), so matching slot padding keeps the header icon and the row checkbox
	// column-centered on the same x and the bulk-apply combo flush with the row's verbosity combo.
	+ SHeaderRow::Column(ColumnIds::Recording)
	.FixedWidth(RecordingColumnWidth)
	.HeaderContentPadding(FMargin(6.f, 3.f, 6.f, 3.f))
	[
		SNew(SHorizontalBox)
		.ToolTipText(LOCTEXT("RecordingColumnTooltip", "Recording: per-category record gate and verbosity cap. Click the icon to toggle the recording state of every filtered category."))
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			// Wrap MakeToggle in the same fixed-width centered SBox the row checkbox uses (see MakeVerbosityCell).
			// MakeToggle's content (icon + underline bar) and the row checkbox's checkmark brush have slightly different intrinsic centering padding;
			// sharing the wrapper guarantees both columns put their checkbox at the same column-relative x.
			SNew(SBox)
			.WidthOverride(HeaderButtonSize)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				MakeToggle(
					FSlateStyleRegistry::FindSlateStyle("RewindDebuggerStyle")->GetBrush("RewindDebugger.Filter.Recording"),
					LOCTEXT("RecordingToggleTooltip", "Toggle recording for every filtered category."),
					[this]()
						{
							return ComputeFilteredRecordingTriState();
						},
					[this](const bool bEnable)
						{
							SetAllFilteredShouldRecord(bEnable);
						})
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			MakeBulkVerbosityMenuButton(
				LOCTEXT("BulkRecordingVerbosityTooltip", "Apply a recording verbosity to every filtered category."),
				[this](const ELogVerbosity::Type InVerbosity)
					{
						ApplyBulkRecordingVerbosity(InVerbosity);
					})
		]
	]

	// Recording-label column - stacked icon + colored underline bar.
	+ SHeaderRow::Column(ColumnIds::RecordingLabel)
	.FixedWidth(RecordingLabelColumnWidth)
	.HeaderContentPadding(FMargin(6.f, 3.f))
	.HAlignHeader(HAlign_Center)
	.HAlignCell(HAlign_Center)
	[
		MakeToggle(
			FAppStyle::GetBrush("Icons.TextEditor"),
			LOCTEXT("RecordingLabelColumnTooltip", "Recording: per-category formatted-label capture gate. Click to toggle for every filtered category."),
			[this]()
				{
					return ComputeFilteredRecordLabelTriState();
				},
			[this](const bool bEnable)
				{
					SetAllFilteredShouldRecordLabel(bEnable);
				})
	]

	// Display column - same layout symmetry as Recording above; see comment there.
	+ SHeaderRow::Column(ColumnIds::Display)
	.FixedWidth(DisplayColumnWidth)
	.HeaderContentPadding(FMargin(6.f, 3.f, 6.f, 3.f))
	[
		SNew(SHorizontalBox)
		.ToolTipText(LOCTEXT("DisplayColumnTooltip", "Display: per-category render gate and verbosity cap. Click the icon to toggle the display state of every filtered category."))
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			// Same 22 px centered wrapper as the Recording header column above; see comment there.
			SNew(SBox)
			.WidthOverride(HeaderButtonSize)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				MakeToggle(
					FAppStyle::GetBrush("Icons.Visible"),
					LOCTEXT("DisplayToggleTooltip", "Toggle display for every filtered category."),
					[this]()
						{
							return ComputeFilteredDisplayTriState();
						},
					[this](const bool bEnable)
						{
							SetAllFilteredShouldRender(bEnable);
						})
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			MakeBulkVerbosityMenuButton(
				LOCTEXT("BulkDisplayVerbosityTooltip", "Apply a display verbosity to every filtered category."),
				[this](const ELogVerbosity::Type InVerbosity)
					{
						ApplyBulkRenderingVerbosity(InVerbosity);
					})
		]
	];

	// Display-label column intentionally not added to the header.
	// IVisualLoggerImmediateRenderSink::Draw* virtuals have no label parameter today.
	// The bit is preserved in the registry / wire / config so a future implementer can flip the column back.
	// @todo: re-enable when IVisualLoggerImmediateRenderSink supports per-shape labels.
}

void SLogCategoryFilter::BuildSwitcher()
{
	// Create switcher widget first since RefreshCategoryList will set the active slot
	SAssignNew(Switcher, SWidgetSwitcher)

	// Slot 0 - Waiting state: throbber while fetching verbosity levels from the remote process.
	+ SWidgetSwitcher::Slot()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SCircularThrobber)
		]
	]

	// Slot 1 - Ready state: recording filter checkbox + category list.
	+ SWidgetSwitcher::Slot()
	[
		SNew(SVerticalBox)

		// Timeout banner: shown only when the snapshot watchdog (TickSnapshotTimeout) fired without a response.
		// Visibility is bound to the per-session bSnapshotTimedOut flag so the banner disappears automatically
		// if a delayed-but-not-lost response eventually lands (the response handler clears the flag).
		// Clicking Retry re-runs SyncVerbosityLevels which re-stamps SnapshotRequestTimeSeconds and re-arms the watchdog.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(4.f, 3.f, 4.f, 0.f))
		[
			SNew(SHorizontalBox)
			.Visibility_Lambda([this]()
				{
					const FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
					return (DebuggerData != nullptr && DebuggerData->bSnapshotTimedOut)
						? EVisibility::Visible
						: EVisibility::Collapsed;
				})
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.55f, 0.15f, 1.0f)))
				.Text(LOCTEXT("RemoteFilterTimedOut", "Remote did not respond to the VLog filter request. The remote process may have been built without UE_DEBUG_RECORDING_ENABLED. Display-side filters still work."))
				.AutoWrapText(true)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
			[
				SNew(SButton)
				.Text(LOCTEXT("RemoteFilterRetry", "Retry"))
				.ToolTipText(LOCTEXT("RemoteFilterRetryTooltip", "Re-send the snapshot request to the remote process."))
				.OnClicked_Lambda([this]()
					{
						SyncVerbosityLevels();
						return FReply::Handled();
					})
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(4.f, 3.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.Padding(FMargin(2.f, 0.f))
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("VerbosityFilteringTooltip", "Whether logging functions based on LogCategories should record an entry based on the category active verbosity level."))
				.IsChecked_Lambda([this]()
					{
						return bUsingVerbosityFilterWhenRecording ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([this](const ECheckBoxState InCheckBoxState)
					{
						SetUseVerbosityLevelFiltering(InCheckBoxState == ECheckBoxState::Checked);
					})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FilteringEnabled", "Use recording filters"))
			]

#if UE_DEBUG_RENDERING_ENABLED
			// "Use display filters" - local mirror of the recording checkbox above.
			// Toggles whether the LOCAL FVisualLogger immediate-render path honors the per-category RenderingMaxVerbosity cap (the value the user picks in the Display column for each row).
			// When off, every VLog shape is dispatched to sinks regardless of category state, matching the legacy "draw everything" behavior.
			// Independent of the recording-side toggle: recording is remote, display is local.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.Padding(FMargin(12.f, 0.f, 2.f, 0.f))
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("UseDisplayFiltersTooltip", "Whether the immediate-render path in this editor process honors the per-category Display verbosity cap.\n"
					"When off, every VLog shape is drawn regardless of the Display column.\n"
					"Local toggle - does not affect the remote recording session."))
				.IsChecked_Lambda([]()
					{
						return FVisualLogger::IsUsingVerbosityFilterWhenRendering() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([](const ECheckBoxState InCheckBoxState)
					{
						// Route through UVisualLoggerUserSettings so the toggle persists to the user's EditorPerProjectUserSettings.ini and survives editor restarts.
						// The setter also mirrors into the FVisualLogger runtime state (read by MatchCategoryFilters / ResolveAndCheckFilter via FVisualLogger::IsUsingVerbosityFilterWhenRendering()).
						GetMutableDefault<UVisualLoggerUserSettings>()->SetUseVerbosityFilterWhenRendering(InCheckBoxState == ECheckBoxState::Checked);
					})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("UseDisplayFilters", "Use display filters"))
			]

			// bSelectedObjectsOnly drives FRewindDebuggerVLog::AddLogEntries (the trace-replay/immediate-render path), so the toggle gates on UE_DEBUG_RENDERING_ENABLED, not UE_DEBUG_RECORDING_ENABLED.
			// In a render-only build the recording UI above (verbosity filter rows) is hidden but this checkbox stays available.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.Padding(FMargin(12.f, 0.f, 2.f, 0.f))
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("SelectedObjectsOnlyTooltip", "When on (default), only VLog entries whose owner is selected in the RewindDebugger track tree are rendered.\n"
					"Disable to render every VLog entry regardless of selection.\n"
					"Persists across editor sessions."))
				.IsChecked_Lambda([]()
					{
						return URewindDebuggerVLogSettings::Get()->bSelectedObjectsOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([](const ECheckBoxState InCheckBoxState)
					{
						LogCategoryFilterSettings::WriteSetting(&URewindDebuggerVLogSettings::bSelectedObjectsOnly, InCheckBoxState == ECheckBoxState::Checked);
					})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SelectedObjectsOnly", "Selected Objects Only"))
			]
#endif // UE_DEBUG_RENDERING_ENABLED

			// Scalability submenu: opens a popup of toggles backed by URewindDebuggerVLogSettings
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(FMargin(12.f, 0.f, 4.f, 0.f))
			[
				SNew(SComboButton)
				.HasDownArrow(false)
				.ContentPadding(FMargin(2.f))
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("ScalabilityMenuTooltip", "Visual log debug-shape scalability options."))
				.OnGetMenuContent(this, &SLogCategoryFilter::BuildScalabilityMenu)
				.ButtonContent()
				[
					SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.Image(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Scalability").GetIcon())
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.MaxDesiredHeight(250.f)
			[
				SAssignNew(ListView, SListView<TSharedPtr<FLogCategoryFilterRow>>)
				.ListItemsSource(&FilteredCategories)
				.HeaderRow(HeaderRow.ToSharedRef())
				.OnGenerateRow(this, &SLogCategoryFilter::OnGenerateRow)
				.ScrollbarVisibility(EVisibility::Visible)
				.SelectionMode(ESelectionMode::None)
			]
		]
	]

	// Slot 2 - No-connection state: shown when no remote session is established.
	+ SWidgetSwitcher::Slot()
	[
		SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Padding(FMargin(10.0f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoRemoteSessionConnected", "No remote session connected.\nConnect to a remote session to manage verbosity filters."))
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
	];
}

static TSharedRef<SWidget> MakeVerbosityCell(
	const TArray<TSharedPtr<ELogVerbosity::Type>>& VerbosityOptions,
	const TFunction<ELogVerbosity::Type()>& GetVerbosity,
	const TFunction<void(ELogVerbosity::Type)>& SetVerbosity,
	const TFunction<bool()>& IsComboEnabled,
	const TFunction<bool()>& IsCheckboxEnabled)
{
	using namespace LogCategoryFilterLayout;
	return SNew(SHorizontalBox)
	.Clipping(EWidgetClipping::ClipToBounds)

	// Enable/Disable checkbox.
	// Wrapped in a fixed-width centered SBox so the checkbox shares the same on-screen envelope (HeaderButtonSize) as the column header's icon-button MakeToggle.
	// Without this, the checkbox renders at its natural ~16px width while the header icon button is 22px, leaving the column-leading visual element about 3 px out of alignment between header and rows.
	+ SHorizontalBox::Slot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(SBox)
		.WidthOverride(HeaderButtonSize)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SCheckBox)
			.IsEnabled(IsCheckboxEnabled)
			.IsChecked_Lambda([GetVerbosity]()
			{
				const ELogVerbosity::Type Verbosity = GetVerbosity();
				return (Verbosity != ELogVerbosity::NoLogging && Verbosity != UnknownVerbosity) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			}
		)
			.OnCheckStateChanged_Lambda([GetVerbosity, SetVerbosity](const ECheckBoxState InState)
				{
					if (InState == ECheckBoxState::Checked)
					{
						const ELogVerbosity::Type Current = GetVerbosity();
						// Treat UnknownVerbosity the same as NoLogging: default to Warning when enabling
						const bool bCurrentIsOff = (Current == ELogVerbosity::NoLogging || Current == UnknownVerbosity);
						SetVerbosity(bCurrentIsOff ? ELogVerbosity::Warning : Current);
					}
					else
					{
						SetVerbosity(ELogVerbosity::NoLogging);
					}
				}
			)
		]
	]

	// Category log picker
	+ SHorizontalBox::Slot()
	.FillWidth(1.f)
	[
		SNew(SComboBox<TSharedPtr<ELogVerbosity::Type>>)
		.IsEnabled(IsComboEnabled)
		.OptionsSource(&VerbosityOptions)
		.OnGenerateWidget_Lambda([](TSharedPtr<ELogVerbosity::Type> InOption)
			{
				return SNew(STextBlock)
				.Text(GetVerbosityAsText(*InOption))
				.ColorAndOpacity(GetVerbosityColor(*InOption))
				.Font(GetVerbosityFont(*InOption));
			}
		)
		.OnSelectionChanged_Lambda([SetVerbosity, GetVerbosity](TSharedPtr<ELogVerbosity::Type> InNewValue, ESelectInfo::Type)
			{
				if (InNewValue && GetVerbosity() != ELogVerbosity::NoLogging)
				{
					SetVerbosity(*InNewValue);
				}
			}
		)
		[
			// FillWidth wrapper so the combo button takes the full slot width regardless of the current text length; keeps row combos sized identically to the header bulk-apply combo even when categories sit at short verbosities like "Log".
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([GetVerbosity]()
					{
						const ELogVerbosity::Type Verbosity = GetVerbosity();
						return Verbosity == ELogVerbosity::NoLogging ? LOCTEXT("NoneVerbositySelected", "None") : GetVerbosityAsText(Verbosity);
					}
				)
				.ColorAndOpacity_Lambda([GetVerbosity]()
					{
						const ELogVerbosity::Type Verbosity = GetVerbosity();
						return Verbosity == ELogVerbosity::NoLogging ? FSlateColor(FLinearColor(0.3f, 0.3f, 0.3f, 1.f)) : GetVerbosityColor(Verbosity);
					}
				)
				.Font_Lambda([GetVerbosity]()
					{
						const ELogVerbosity::Type Verbosity = GetVerbosity();
						return Verbosity == ELogVerbosity::NoLogging ? FAppStyle::GetFontStyle("NormalFont") : GetVerbosityFont(Verbosity);
					}
				)
			]
		]
	];
}

class SLogCategoryFilterRow : public SMultiColumnTableRow<TSharedPtr<FLogCategoryFilterRow>>
{
public:
	SLATE_BEGIN_ARGS(SLogCategoryFilterRow) {}
		SLATE_ARGUMENT(TSharedPtr<FLogCategoryFilterRow>, Item)
		SLATE_ARGUMENT(TArray<TSharedPtr<ELogVerbosity::Type>>, VerbosityOptions)
		SLATE_ARGUMENT(TFunction<void(FName, ELogVerbosity::Type)>, OnSetRecordingVerbosity)
		// Recording label column callbacks: remote-authoritative path, parallel to the verbosity callback above.
		SLATE_ARGUMENT(TFunction<void(FName, bool)>, OnSetRecordingLabel)
		SLATE_ARGUMENT(TFunction<bool(FName)>, GetRecordingLabel)
		// Race-prevention predicate: returns false when the session is mid-round-trip waiting on a remote response (FVLogExtensionSessionData::bPendingRefresh).
		// The recording cells AND this predicate into their IsEnabled gates so clicks during pending refresh don't queue contradictory commands.
		SLATE_ARGUMENT(TFunction<bool()>, CanChangeCategoryVerbosity)
		SLATE_STYLE_ARGUMENT(FTableRowStyle, RowStyle)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		Item = InArgs._Item;
		VerbosityOptions = InArgs._VerbosityOptions;
		OnSetRecordingVerbosity = InArgs._OnSetRecordingVerbosity;
		OnSetRecordingLabel = InArgs._OnSetRecordingLabel;
		GetRecordingLabel = InArgs._GetRecordingLabel;
		CanChangeCategoryVerbosity = InArgs._CanChangeCategoryVerbosity;

		SMultiColumnTableRow::Construct(
			SMultiColumnTableRow::FArguments()
				.Padding(FMargin(5, 2))
				.Style(InArgs._RowStyle),
			InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnId) override
	{
		const FName CategoryName = Item->CategoryName;

		if (InColumnId == ColumnIds::Category)
		{
			// No SBox padding wrapper: the row's outer Padding(5, 2) already provides the +5 px left indent that aligns row text with the header's HeaderContentPadding(5, 5).
			return SNew(STextBlock)
				.Text(FText::FromName(CategoryName))
				.ToolTipText(FText::FromName(CategoryName))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Font(FAppStyle::GetFontStyle("NormalFont"));
		}

		if (InColumnId == ColumnIds::Recording)
		{
			auto GetRecordingVerbosity = [Item = Item]()
			{
				return Item->GetRecordingVerbosity();
			};

			auto SetRecordingVerbosity = [Item = Item, OnSet = OnSetRecordingVerbosity](const ELogVerbosity::Type InVerbosity)
			{
				// No optimistic local write — the row's verbosity is only updated once the server response arrives (via the Sync callback).
				if (OnSet)
				{
					OnSet(Item->CategoryName, InVerbosity);
				}
			};

			// Combo enabled if the category is recording AND we are not mid-round-trip on a previous command.
			// The CanChange predicate gates against bPendingRefresh so a pending response cannot be raced by a fresh per-row click.
			auto CategoryRecordingEnabled = [Item = Item, CanChange = CanChangeCategoryVerbosity]()
			{
				const bool bIsActive = Item->bSnapshotApplied && Item->GetRecordingVerbosity() != ELogVerbosity::NoLogging;
				return bIsActive && (!CanChange || CanChange());
			};

			auto IsCheckboxEnabled = [Item = Item, CanChange = CanChangeCategoryVerbosity]()
			{
				return Item->bSnapshotApplied && (!CanChange || CanChange());
			};

			// Padding chosen to align the per-row checkbox + combo with the column header content:
			// the header has HeaderContentPadding(6, 3) so its leftmost element starts 6px from the column edge,
			// and the cell's internal Slot(checkbox) Padding(2, 0, 2, 0) places the checkbox another ~2px in.
			return SNew(SBox)
			.Padding(FMargin(6.f, 0.f, 6.f, 0.f))
			[
				MakeVerbosityCell(VerbosityOptions, GetRecordingVerbosity, SetRecordingVerbosity, CategoryRecordingEnabled, IsCheckboxEnabled)
			];
		}

		if (InColumnId == ColumnIds::RecordingLabel)
		{
			// Recording label cell: a single SCheckBox bound to the per-row RecordLabel bit on the remote.
			// IsEnabled gates on category state being known AND not mid-pending-refresh; mirrors the recording-verbosity cell's enable rule.
			auto IsCategoryKnown = [Item = Item, CanChange = CanChangeCategoryVerbosity]()
			{
				return Item->bSnapshotApplied && (!CanChange || CanChange());
			};

			// HAlignCell(HAlign_Center) on the column slot already centers this widget; an extra left padding here would offset 
			// the checkbox away from the column center and break alignment with the centered header content above.
			return SNew(SBox)
			.HAlign(HAlign_Center)
			[
				SNew(SCheckBox)
				.IsEnabled_Lambda(IsCategoryKnown)
				.IsChecked_Lambda([CategoryName, Get = GetRecordingLabel]()
				{
					return (Get && Get(CategoryName)) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([CategoryName, OnSet = OnSetRecordingLabel](const ECheckBoxState InState)
				{
					if (OnSet)
					{
						OnSet(CategoryName, InState == ECheckBoxState::Checked);
					}
				})
			];
		}

		if (InColumnId == ColumnIds::Display)
		{
			// UVisualLoggerUserSettings::DisplayCategoryStates is the persistent source of truth for both the trace-replay and immediate-render paths.
			// The setter routes through the typed setter helpers, which write the struct field, persist via SaveConfig, and mirror the value into the FVisualLogger runtime registry.
			// The getter checks bShouldRender to surface the "off" state.
			auto GetDisplayVerbosity = [CategoryName]()
			{
				if (const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName))
				{
					return State->bShouldRender ? State->GetRenderingMaxVerbosity() : ELogVerbosity::NoLogging;
				}
				return ELogVerbosity::NoLogging;
			};

			auto SetDisplayVerbosity = [CategoryName](const ELogVerbosity::Type InVerbosity)
			{
				// Single SaveConfig per click: pass bSaveConfig=false on the first setter and let the second setter persist.
				// (The NoLogging branch only calls one setter so the default save is fine.)
				UVisualLoggerUserSettings* VisLogSettings = GetMutableDefault<UVisualLoggerUserSettings>();
				if (InVerbosity == ELogVerbosity::NoLogging)
				{
					VisLogSettings->SetCategoryShouldRender(CategoryName, false);
				}
				else
				{
					VisLogSettings->SetCategoryShouldRender(CategoryName, true, /*bSaveConfig=*/false);
					VisLogSettings->SetCategoryRenderingVerbosity(CategoryName, InVerbosity);
				}
			};

			auto CategoryDisplayEnabled = [CategoryName]()
			{
				const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName);
				return State != nullptr && State->bShouldRender;
			};

			auto IsDisplayCheckboxEnabled = []()
			{
				return true;
			};

			// Padding mirrors the recording cell so both columns' rows line up under their headers.
			return SNew(SBox)
			.Padding(FMargin(6.f, 0.f, 6.f, 0.f))
			[
				MakeVerbosityCell(VerbosityOptions, GetDisplayVerbosity, SetDisplayVerbosity, CategoryDisplayEnabled, IsDisplayCheckboxEnabled)
			];
		}

		// ColumnIds::DisplayLabel cell intentionally omitted; the column header is not added today.
		// See BuildHeaderRow for the rationale (sink interface lacks a label parameter).
		// The cell branch needs to be restored together with the header column when re-enabling.

		// Unknown column: return an empty placeholder so the table layout stays well-formed if a new column is added to the header but not yet wired here.
		return SNullWidget::NullWidget;
	}

private:
	TSharedPtr<FLogCategoryFilterRow> Item;
	TArray<TSharedPtr<ELogVerbosity::Type>> VerbosityOptions;
	TFunction<void(FName, ELogVerbosity::Type)> OnSetRecordingVerbosity;
	TFunction<void(FName, bool)> OnSetRecordingLabel;
	TFunction<bool(FName)> GetRecordingLabel;
	TFunction<bool()> CanChangeCategoryVerbosity;
};

TSharedRef<ITableRow> SLogCategoryFilter::OnGenerateRow(TSharedPtr<FLogCategoryFilterRow> InItem, const TSharedRef<STableViewBase>& InTable)
{
	return SNew(SLogCategoryFilterRow, InTable)
		.Item(InItem)
		.VerbosityOptions(VerbosityOptions)
		.RowStyle(&RowStyle)
		.OnSetRecordingVerbosity([this](const FName InName, const ELogVerbosity::Type InVerbosity)
		{
			SetCategoryRecordingVerbosity(InName, InVerbosity);
		})
		.OnSetRecordingLabel([this](const FName InName, const bool bRecordLabel)
		{
			SetCategoryShouldRecordLabel(InName, bRecordLabel);
		})
		.GetRecordingLabel([this](const FName InName)
		{
			return GetCategoryShouldRecordLabel(InName);
		})
		.CanChangeCategoryVerbosity([this]()
		{
			return CanChangeCategoryVerbosity(NAME_None);
		});
}

void SLogCategoryFilter::RefreshCategoryList()
{
	AllCategories.Empty();

	auto InsertFunc = [&AllCategories = AllCategories](const FName& LogCategory)
		{
			int32 InsertIndex = 0;
			for (InsertIndex = AllCategories.Num() - 1; InsertIndex >= 0; --InsertIndex)
			{
				TSharedPtr<FLogCategoryFilterRow> CheckCategory = AllCategories[InsertIndex];
				// No duplicates
				if (!CheckCategory.IsValid() || CheckCategory->CategoryName == LogCategory)
				{
					return;
				}

				if (CheckCategory->CategoryName.Compare(LogCategory) < 0)
				{
					break;
				}
			}
			// PackedState defaults to FCategoryFilterPackedState::DefaultWord; bSnapshotApplied stays false until ApplyDebuggerDataToRows lands a remote response.
			// Column callbacks gate on Item->bSnapshotApplied to avoid acting on the not-yet-hydrated default.
			AllCategories.Insert(MakeShareable(new FLogCategoryFilterRow{ .CategoryName = LogCategory }), InsertIndex + 1);
		};

	// Seed from settings first so categories the user previously configured appear in the list even when
	// the analysis session has not yet observed them this run - e.g. before recording starts, or for
	// categories that only fire at specific in-game events.
	// The analysis session pass below adds any additional categories discovered in the trace, deduplicated by InsertFunc.
	// All three settings maps are walked so a category configured on ANY tier (project recording defaults, user recording override, or user display state) shows up in the list.
	const UVisualLoggerUserSettings* UserSettings = GetDefault<UVisualLoggerUserSettings>();
	const UVisualLoggerSettings* ProjectSettings = GetDefault<UVisualLoggerSettings>();
	for (const TPair<FName, FVisualLoggerCategoryDisplayState>& Pair : UserSettings->DisplayCategoryStates)
	{
		InsertFunc(Pair.Key);
	}
	for (const TPair<FName, FVisualLoggerCategoryRecordingState>& Pair : UserSettings->RecordingCategoryStates)
	{
		InsertFunc(Pair.Key);
	}
	if (ProjectSettings != nullptr)
	{
		for (const TPair<FName, FVisualLoggerCategoryRecordingState>& Pair : ProjectSettings->DefaultRecordingStates)
		{
			InsertFunc(Pair.Key);
		}
	}

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (const TraceServices::IAnalysisSession* Session = RewindDebugger ? RewindDebugger->GetAnalysisSession() : nullptr)
	{
		if (const IVisualLoggerProvider* VisualLoggerProvider = Session->ReadProvider<IVisualLoggerProvider>("VisualLoggerProvider"))
		{
			TraceServices::FProviderReadScopeLock ProviderReadScope(*VisualLoggerProvider);
			VisualLoggerProvider->EnumerateCategories([InsertFunc](const FName& Category)
				{
					InsertFunc(Category);
				});
		}
	}

	// Re-measure in case newly discovered categories are wider than the initial build-time measurement.
	// The column reads CategoryColumnWidth through a TAttribute<float> delegate on each ArrangeChildren pass,
	// so updating the member is enough; we just need to ask the header row to relayout.
	// SetColumnWidth is intentionally NOT used here - it overwrites the attribute binding with a static float,
	// which would freeze the column at the next-discovered-category-name's width and never grow again.
	const float PreviousWidth = CategoryColumnWidth;
	MeasureCategoryColumnWidth();
	if (HeaderRow && CategoryColumnWidth != PreviousWidth)
	{
		HeaderRow->Invalidate(EInvalidateWidgetReason::Layout);
	}

	// Fetch verbosity levels from the remote process
	SyncVerbosityLevels();

	// Reapply the current search text
	OnSearchTextChanged(SearchText);
}

void SLogCategoryFilter::SyncVerbosityLevels()
{
#if WITH_TRACE_BASED_DEBUGGERS

	// Default to NoConnection so any early return without an explicit assignment (no live session, empty category list, missing DebuggerData)
	// lands on the right slot rather than flashing a blank Ready widget.
	int32 SwitcherStateIndex = SwitcherSlotIndexForNoConnectionState;
	ON_SCOPE_EXIT
	{
		if (Switcher)
		{
			Switcher->SetActiveWidgetIndex(SwitcherStateIndex);
		}
	};

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();

	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger ? RewindDebugger->GetSelectedDebugSessionInfo() : nullptr;

	if (!SessionInfo.IsValid() || !RemoteSessionsManager.IsValid())
	{
		// No live session: recording verbosity controls are unavailable, but display verbosity still works.
		// Show the category rows as long as there's analysis data to display; fall back to the no-connection placeholder only when there is truly nothing to show.
		const bool bHasDisplayableCategories = RewindDebugger && (RewindDebugger->GetAnalysisSession() != nullptr) && !AllCategories.IsEmpty();
		SetRecordingColumnVisibility(false);
		SwitcherStateIndex = bHasDisplayableCategories ? SwitcherSlotIndexForReadyState : SwitcherSlotIndexForNoConnectionState;
		return;
	}

	// Nothing to sync if the list of known categories is empty
	if (AllCategories.IsEmpty())
	{
		return;
	}

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return;
	}

	// Mark session data as pending response
	DebuggerData->bPendingRefresh = true;

	// Clear any stale timeout from a previous sync attempt; the new request gets its own deadline.
	DebuggerData->bSnapshotTimedOut = false;

	// Invalidate the previous "snapshot received" state.
	// Without this, a Retry after a previous timeout (which set bSnapshotReceived=true to unblock the switcher) would re-register a watchdog that immediately
	// self-stops at its first tick because the flag is still set, leaving the widget stuck in Waiting if the remote remains unresponsive.
	DebuggerData->bSnapshotReceived = false;

	// Record the moment we publish the request so the timeout ticker can measure elapsed time independently
	// of when the widget was constructed or last rebound. 0.0 means no request in flight, so a real timestamp here unambiguously signals "request is in flight".
	DebuggerData->SnapshotRequestTimeSeconds = FPlatformTime::Seconds();

	// Hide the categories and display feedback for the waiting state
	SwitcherStateIndex = SwitcherSlotIndexForWaitingState;

	// Register callback when the response is received.
	// The snapshot response carries the per-category PackedState for every registered VLog filter row plus the global bUseVerbosityFilterWhenRecording toggle,
	// populated into FVLogExtensionSessionData::VisualLoggerCategoryFiltersByName by the controller handler in RewindDebuggerVLogRuntime.cpp.
	// ApplyDebuggerDataToRows extracts the per-category data from the cumulative mirror;
	// the helper is shared with SetUseVerbosityLevelFiltering so a primary-toggle rebind cannot silently swallow a snapshot response that lands in between.
	DebuggerData->OnDataUpdated.BindSPLambda(this, [this]()
		{
			ApplyDebuggerDataToRows();
		});

	// Send the snapshot request - the response carries PackedState for every registered category
	// plus the bUseVerbosityFilterWhenRecording toggle in a single round-trip.
	RemoteSessionsManager->SendCommand(SessionInfo->Address, FVisualLoggerFilterSnapshotMessage{});

	// Arm the timeout watchdog. If the remote runs without UE_DEBUG_RECORDING_ENABLED (older build, or stripped plugin),
	// or if the response is lost in transport, the widget would otherwise stay in the Waiting slot forever.
	// The ticker is auto-unregistered when the widget is destroyed; we additionally Stop early as soon as the response lands.
	RegisterActiveTimer(SnapshotTimeoutTickInterval, FWidgetActiveTimerDelegate::CreateSP(this, &SLogCategoryFilter::TickSnapshotTimeout));
#endif // WITH_TRACE_BASED_DEBUGGERS
}

EActiveTimerReturnType SLogCategoryFilter::TickSnapshotTimeout(double InCurrentTime, float InDeltaTime)
{
#if WITH_TRACE_BASED_DEBUGGERS
	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return EActiveTimerReturnType::Stop;
	}

	// Response already landed (real snapshot or a previous timeout fired and stayed): nothing to watch for.
	if (DebuggerData->bSnapshotReceived)
	{
		return EActiveTimerReturnType::Stop;
	}

	// Either no request is in flight (SnapshotRequestTimeSeconds == 0) or we have not yet hit the grace period.
	if (DebuggerData->SnapshotRequestTimeSeconds <= 0.0)
	{
		return EActiveTimerReturnType::Stop;
	}

	const double Elapsed = FPlatformTime::Seconds() - DebuggerData->SnapshotRequestTimeSeconds;
	if (Elapsed < SnapshotResponseTimeoutSeconds)
	{
		return EActiveTimerReturnType::Continue;
	}

	// Timeout. Flip the switcher out of Waiting by setting bSnapshotReceived; ApplyDebuggerDataToRows reads
	// it and moves to the Ready slot with an empty mirror (no recording column, display-side filters still work).
	// bPendingRefresh is cleared so cells become interactive (recording column will be hidden, but the path is consistent).
	DebuggerData->bSnapshotTimedOut = true;
	DebuggerData->bSnapshotReceived = true;
	DebuggerData->bPendingRefresh = false;

	// The remote did not advertise recording or rendering support; default both flags to false so the UI hides every remote-driven control.
	DebuggerData->bRemoteRecordingSupported = false;
	DebuggerData->bRemoteRenderingSupported = false;
	ApplyDebuggerDataToRows();
#endif // WITH_TRACE_BASED_DEBUGGERS
	return EActiveTimerReturnType::Stop;
}

void SLogCategoryFilter::ApplyDebuggerDataToRows()
{
	bool bSnapshotReceived = false;
	if (FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		for (const TSharedPtr<FLogCategoryFilterRow>& Item : AllCategories)
		{
			if (!Item)
			{
				continue;
			}
			if (const uint32* PackedState = DebuggerData->VisualLoggerCategoryFiltersByName.Find(Item->CategoryName))
			{
				Item->PackedState = *PackedState;
				Item->bSnapshotApplied = true;
			}
			// Intentionally no else-branch: per-category response handlers fire one at a time over the message bus, but the mirror is cumulative.
			// Categories that have not yet been observed keep their initial Item->bSnapshotApplied=false
			// (set at row construction in BuildCategoryRows) until their actual response lands.
		}
		bUsingVerbosityFilterWhenRecording = DebuggerData->bUsingVerbosityFilterWhenRecording;
		bSnapshotReceived = DebuggerData->bSnapshotReceived;
	}

	// Recording column visibility ANDs the user's primary toggle with the remote's reported capability.
	// On timeout (bRemoteRecordingSupported=false set by TickSnapshotTimeout) or render-only remotes,
	// we keep the column hidden even if bUsingVerbosityFilterWhenRecording is stale-true.
	const FVLogExtensionSessionData* CachedDebuggerData = GetVLogExtensionData();
	const bool bRemoteRecordingSupported = (CachedDebuggerData != nullptr) && CachedDebuggerData->bRemoteRecordingSupported;
	SetRecordingColumnVisibility(bUsingVerbosityFilterWhenRecording && bRemoteRecordingSupported);

	// Only flip to Ready once a full snapshot has been received. A state-change or per-category
	// response that lands ahead of the snapshot would otherwise reveal a list of rows that are
	// all still UnknownVerbosity. The switcher remains in Waiting until the snapshot fills the mirror.
	if (Switcher && bSnapshotReceived)
	{
		Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForReadyState);
	}

	// Force row repaint after the switcher flip so mutated Item data is visible.
	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

void SLogCategoryFilter::SetUseVerbosityLevelFiltering(const bool bEnable)
{
#if WITH_TRACE_BASED_DEBUGGERS
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (RewindDebugger == nullptr)
	{
		return;
	}

	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger->GetSelectedDebugSessionInfo();
	if (!SessionInfo.IsValid() || !RemoteSessionsManager.IsValid())
	{
		// Can't send request without a valid sessions managers and an active session
		return;
	}

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return;
	}

	// Mark session data as pending response
	DebuggerData->bPendingRefresh = true;

	// Hide the categories and display feedback for the waiting state
	if (Switcher)
	{
		Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForWaitingState);
	}

	// Register callback when the response is received.
	// Both this rebind (primary-toggle command) and SyncVerbosityLevels (snapshot command) share ApplyDebuggerDataToRows:
	// OnDataUpdated is a single-slot FSimpleDelegate, so if a snapshot response lands while this narrower primary-toggle binding
	// is in place a non-shared narrower lambda would silently swallow the row data.
	// The shared helper is idempotent across both response shapes (snapshot vs. primary-toggle response).
	DebuggerData->OnDataUpdated.BindSPLambda(this, [this]()
		{
			ApplyDebuggerDataToRows();
		});

	// Send command to enable/disable the filtering
	RemoteSessionsManager->SendCommand(SessionInfo->Address, FVerbosityFilteringStateChangeCommandMessage{ .bEnableFiltering = bEnable });
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetRecordingColumnVisibility(const bool bVisible)
{
	if (HeaderRow)
	{
		// The recording-label column tracks the recording column's visibility: when the primary toggle
		// is off the per-category record gate is bypassed anyway, so the label gate has no observable effect.
		HeaderRow->SetShowGeneratedColumn(ColumnIds::Recording, bVisible);
		HeaderRow->SetShowGeneratedColumn(ColumnIds::RecordingLabel, bVisible);
	}

	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

void SLogCategoryFilter::SetCategoryRecordingVerbosity(const FName InCategoryName, const ELogVerbosity::Type InVerbosity) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	// Persist the user override locally. NoLogging maps to "ShouldRecord = false" + leaves the verbosity cap alone (matching the message-bus encoding below).
	{
		UVisualLoggerUserSettings* UserSettings = GetMutableDefault<UVisualLoggerUserSettings>();
		if (InVerbosity == ELogVerbosity::NoLogging)
		{
			UserSettings->SetCategoryShouldRecord(InCategoryName, false);
		}
		else
		{
			// Single SaveConfig per click - first setter passes bSaveConfig=false, second persists.
			UserSettings->SetCategoryShouldRecord(InCategoryName, true, /*bSaveConfig=*/false);
			UserSettings->SetCategoryRecordingVerbosity(InCategoryName, InVerbosity);
		}
	}

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (RewindDebugger == nullptr)
	{
		return;
	}

	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger->GetSelectedDebugSessionInfo();

	if (!SessionInfo.IsValid() || !RemoteSessionsManager.IsValid())
	{
		// Can't send request without a valid sessions managers and an active session
		return;
	}

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return;
	}

	// Mark session data as pending response
	DebuggerData->bPendingRefresh = true;

	// Hide the categories and display feedback for the waiting state
	if (Switcher)
	{
		Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForWaitingState);
	}

	// No custom OnDataUpdated binding here — the SyncVerbosityLevels callback installed on the last RefreshCategoryList
	// remains bound and will faithfully apply whatever the server echoes back (including UnknownVerbosity for
	// categories the remote did not find). This keeps the UI server-authoritative instead of masking not-found
	// results with the user's requested value.

	// Build the new filter PackedState.
	// NoLogging means "off" - clear ShouldRecord; otherwise set ShouldRecord AND write the verbosity into the RecordingMaxVerbosity bits.
	// The FieldMask scopes the apply to those two fields so other bits (rendering, labels, forced-off) are preserved.
	const uint16 FieldMask = static_cast<uint16>(VisualLogger::EFilterField::RecordingMaxVerbosity)
		| static_cast<uint16>(VisualLogger::EFilterField::ShouldRecord);

	VisualLogger::FCategoryFilterPackedState NewState(0);
	if (InVerbosity != ELogVerbosity::NoLogging)
	{
		NewState.SetRecordingMaxVerbosity(InVerbosity);
		NewState.SetShouldRecord(true);
	}

	FVisualLoggerPerCategoryFilterCommandMessage Command;
	Command.Payload.CategoryName = InCategoryName;
	Command.Payload.PackedState = NewState.Word;
	Command.FieldMask = FieldMask;
	RemoteSessionsManager->SendCommand(SessionInfo->Address, Command);

#endif // WITH_TRACE_BASED_DEBUGGERS
}

ELogVerbosity::Type SLogCategoryFilter::GetCategoryRecordingVerbosity(const FName InCategoryName) const
{
	// Project the recording-side fields out of the unified PackedState mirror.
	// "ShouldRecord = false" maps to NoLogging in the widget surface (matches the projection ApplyDebuggerDataToRows applies to Item->Verbosity).
	// Categories absent from the mirror have not been observed in any snapshot or per-category response yet; surface UnknownVerbosity so the row renders "(unknown)".
	if (const FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		if (const uint32* PackedState = DebuggerData->VisualLoggerCategoryFiltersByName.Find(InCategoryName))
		{
			const VisualLogger::FCategoryFilterPackedState FilterState(*PackedState);
			return FilterState.ShouldRecord() ? FilterState.GetRecordingMaxVerbosity() : ELogVerbosity::NoLogging;
		}
	}

	return UnknownVerbosity;
}

bool SLogCategoryFilter::CanChangeCategoryVerbosity(const FName InCategoryName) const
{
	// Prevent users from changing again the verbosity while we wait for the confirmation from the remote process.
	if (const FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		if (DebuggerData->bPendingRefresh)
		{
			return false;
		}

		return true;
	}

	return false;
}

void SLogCategoryFilter::SetCategoryShouldRecord(const FName InCategoryName, const bool bShouldRecord) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	// Persist the user override locally first so future sessions hydrate this preference at PostInitProperties.
	// The runtime mirror inside the setter only touches the local editor's FVisualLogger; the message below carries the change to the active remote.
	GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryShouldRecord(InCategoryName, bShouldRecord);

	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}

	VisualLogger::FCategoryFilterPackedState NewState(0);
	NewState.SetShouldRecord(bShouldRecord);

	// Optimistic local-mirror update so the header tri-state reflects the click immediately, rather than waiting for the message-bus round-trip.
	// The PerCategoryFilter response handler will overwrite this value on arrival, correcting if the remote disagreed.
	if (FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		uint32& StoredWord = DebuggerData->VisualLoggerCategoryFiltersByName.FindOrAdd(InCategoryName);
		VisualLogger::FCategoryFilterPackedState Stored(StoredWord);
		Stored.SetShouldRecord(bShouldRecord);
		StoredWord = Stored.Word;
	}

	FVisualLoggerPerCategoryFilterCommandMessage Command;
	Command.Payload.CategoryName = InCategoryName;
	Command.Payload.PackedState = NewState.Word;
	Command.FieldMask = static_cast<uint16>(VisualLogger::EFilterField::ShouldRecord);
	RemoteSessionsManager->SendCommand(SessionInfo->Address, Command);
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetCategoryShouldRecordLabel(const FName InCategoryName, const bool bRecordLabel) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	// Persist the user override locally - see SetCategoryShouldRecord for the rationale.
	GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryShouldRecordLabel(InCategoryName, bRecordLabel);

	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}

	VisualLogger::FCategoryFilterPackedState NewState(0);
	NewState.SetShouldRecordLabel(bRecordLabel);

	// Optimistic local-mirror update - see SetCategoryShouldRecord for the rationale.
	if (FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		uint32& StoredWord = DebuggerData->VisualLoggerCategoryFiltersByName.FindOrAdd(InCategoryName);
		VisualLogger::FCategoryFilterPackedState Stored(StoredWord);
		Stored.SetShouldRecordLabel(bRecordLabel);
		StoredWord = Stored.Word;
	}

	FVisualLoggerPerCategoryFilterCommandMessage Command;
	Command.Payload.CategoryName = InCategoryName;
	Command.Payload.PackedState = NewState.Word;
	Command.FieldMask = static_cast<uint16>(VisualLogger::EFilterField::RecordLabel);
	RemoteSessionsManager->SendCommand(SessionInfo->Address, Command);
#endif // WITH_TRACE_BASED_DEBUGGERS
}

bool SLogCategoryFilter::GetCategoryShouldRecordLabel(const FName InCategoryName) const
{
	if (FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		if (const uint32* PackedState = DebuggerData->VisualLoggerCategoryFiltersByName.Find(InCategoryName))
		{
			const VisualLogger::FCategoryFilterPackedState FilterState(*PackedState);
			return FilterState.ShouldRecordLabel();
		}
	}
	return false;
}

void SLogCategoryFilter::ApplyBulkRecordingVerbosity(const ELogVerbosity::Type InVerbosity)
{
#if WITH_TRACE_BASED_DEBUGGERS
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}

	// Bulk verbosity also flips ShouldRecord so picking a verbosity always implies "enable for that verbosity", matching the per-row picker semantics.
	// NoLogging here would not be a valid user pick (the bulk menu omits it), so we do not need a NoLogging branch.
	//
	// One per-category command is sent per filtered row rather than a single FVisualLoggerBulkFilterCommandMessage:
	// the bulk message hits EVERY registered category on the remote, but this menu is scoped to the search-filtered subset visible in the widget.
	// Sending N targeted commands preserves the "only what the user sees" semantic.
	VisualLogger::FCategoryFilterPackedState NewState(0);
	NewState.SetRecordingMaxVerbosity(InVerbosity);
	NewState.SetShouldRecord(InVerbosity != ELogVerbosity::NoLogging);
	const uint16 FieldMask = static_cast<uint16>(VisualLogger::EFilterField::RecordingMaxVerbosity)
		| static_cast<uint16>(VisualLogger::EFilterField::ShouldRecord);

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();

	// Persist user overrides locally - one SaveConfig at the end of the loop instead of 2N ini writes.
	// Same pattern as ApplyBulkRenderingVerbosity below.
	UVisualLoggerUserSettings* UserSettings = GetMutableDefault<UVisualLoggerUserSettings>();

	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		UserSettings->SetCategoryShouldRecord(Item->CategoryName, InVerbosity != ELogVerbosity::NoLogging, /*bSaveConfig=*/false);
		UserSettings->SetCategoryRecordingVerbosity(Item->CategoryName, InVerbosity, /*bSaveConfig=*/false);

		// Optimistic local-mirror update so the tri-state header indicator snaps to the new state
		// without waiting for N message-bus round-trips. See SetCategoryShouldRecord for full rationale.
		if (DebuggerData)
		{
			uint32& StoredWord = DebuggerData->VisualLoggerCategoryFiltersByName.FindOrAdd(Item->CategoryName);
			VisualLogger::FCategoryFilterPackedState Stored(StoredWord);
			Stored.SetRecordingMaxVerbosity(InVerbosity);
			Stored.SetShouldRecord(InVerbosity != ELogVerbosity::NoLogging);
			StoredWord = Stored.Word;
		}

		FVisualLoggerPerCategoryFilterCommandMessage Command;
		Command.Payload.CategoryName = Item->CategoryName;
		Command.Payload.PackedState = NewState.Word;
		Command.FieldMask = FieldMask;
		RemoteSessionsManager->SendCommand(SessionInfo->Address, Command);
	}
	UserSettings->SaveConfig();
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetAllFilteredShouldRecord(const bool bShouldRecord)
{
#if WITH_TRACE_BASED_DEBUGGERS
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}

	VisualLogger::FCategoryFilterPackedState NewState(0);
	NewState.SetShouldRecord(bShouldRecord);
	const uint16 FieldMask = static_cast<uint16>(VisualLogger::EFilterField::ShouldRecord);

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();

	UVisualLoggerUserSettings* UserSettings = GetMutableDefault<UVisualLoggerUserSettings>();

	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		UserSettings->SetCategoryShouldRecord(Item->CategoryName, bShouldRecord, /*bSaveConfig=*/false);

		// Optimistic local-mirror update - see SetCategoryShouldRecord for full rationale.
		// Without this, the tri-state header indicator would not snap to AllOn/AllOff on a bulk click;
		// per-row clicks already snap, so this preserves UI parity.
		if (DebuggerData)
		{
			uint32& StoredWord = DebuggerData->VisualLoggerCategoryFiltersByName.FindOrAdd(Item->CategoryName);
			VisualLogger::FCategoryFilterPackedState Stored(StoredWord);
			Stored.SetShouldRecord(bShouldRecord);
			StoredWord = Stored.Word;
		}

		FVisualLoggerPerCategoryFilterCommandMessage Command;
		Command.Payload.CategoryName = Item->CategoryName;
		Command.Payload.PackedState = NewState.Word;
		Command.FieldMask = FieldMask;
		RemoteSessionsManager->SendCommand(SessionInfo->Address, Command);
	}
	UserSettings->SaveConfig();
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetAllFilteredShouldRecordLabel(const bool bRecordLabel)
{
#if WITH_TRACE_BASED_DEBUGGERS
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}

	VisualLogger::FCategoryFilterPackedState NewState(0);
	NewState.SetShouldRecordLabel(bRecordLabel);
	constexpr uint16 FieldMask = static_cast<uint16>(VisualLogger::EFilterField::RecordLabel);

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();

	UVisualLoggerUserSettings* UserSettings = GetMutableDefault<UVisualLoggerUserSettings>();

	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		UserSettings->SetCategoryShouldRecordLabel(Item->CategoryName, bRecordLabel, /*bSaveConfig=*/false);

		// Optimistic local-mirror update - see SetCategoryShouldRecord for full rationale.
		if (DebuggerData)
		{
			uint32& StoredWord = DebuggerData->VisualLoggerCategoryFiltersByName.FindOrAdd(Item->CategoryName);
			VisualLogger::FCategoryFilterPackedState Stored(StoredWord);
			Stored.SetShouldRecordLabel(bRecordLabel);
			StoredWord = Stored.Word;
		}

		FVisualLoggerPerCategoryFilterCommandMessage Command;
		Command.Payload.CategoryName = Item->CategoryName;
		Command.Payload.PackedState = NewState.Word;
		Command.FieldMask = FieldMask;
		RemoteSessionsManager->SendCommand(SessionInfo->Address, Command);
	}
	UserSettings->SaveConfig();
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::ApplyBulkRenderingVerbosity(const ELogVerbosity::Type InVerbosity)
{
	// Display side is local-authoritative: UVisualLoggerUserSettings setters write the struct field, mirror
	// to the FVisualLogger runtime registry, and (when bSaveConfig is true) persist to ini.
	// The bulk menu omits NoLogging so InVerbosity is always a real verbosity here; the verbosity setter implies
	// "enable for that verbosity", matching the per-row picker semantics.
	//
	// Single SaveConfig at the end of the loop rather than 2N ini writes (one per setter call per row).
	UVisualLoggerUserSettings* VisLogSettings = GetMutableDefault<UVisualLoggerUserSettings>();
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		VisLogSettings->SetCategoryShouldRender(Item->CategoryName, true, /*bSaveConfig=*/false);
		VisLogSettings->SetCategoryRenderingVerbosity(Item->CategoryName, InVerbosity, /*bSaveConfig=*/false);
	}
	VisLogSettings->SaveConfig();

	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

void SLogCategoryFilter::SetAllFilteredShouldRender(const bool bShouldRender)
{
	// See ApplyBulkRenderingVerbosity for the bSaveConfig batching rationale.
	UVisualLoggerUserSettings* VisLogSettings = GetMutableDefault<UVisualLoggerUserSettings>();
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		VisLogSettings->SetCategoryShouldRender(Item->CategoryName, bShouldRender, /*bSaveConfig=*/false);
	}
	VisLogSettings->SaveConfig();

	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredRecordingTriState() const
{
	// Recording state lives on the remote and is mirrored into VisualLoggerCategoryFiltersByName on
	// snapshot/response. Categories absent from the mirror (or with no debugger data at all) count as Off.
	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	return TriState::Compute(FilteredCategories, [DebuggerData](const FName CategoryName)
	{
		if (DebuggerData == nullptr)
		{
			return false;
		}
		const uint32* PackedState = DebuggerData->VisualLoggerCategoryFiltersByName.Find(CategoryName);
		return PackedState != nullptr && VisualLogger::FCategoryFilterPackedState(*PackedState).ShouldRecord();
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredRecordLabelTriState() const
{
	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	return TriState::Compute(FilteredCategories, [DebuggerData](const FName CategoryName)
	{
		if (DebuggerData == nullptr)
		{
			return false;
		}
		const uint32* PackedState = DebuggerData->VisualLoggerCategoryFiltersByName.Find(CategoryName);
		return PackedState != nullptr && VisualLogger::FCategoryFilterPackedState(*PackedState).ShouldRecordLabel();
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredDisplayTriState() const
{
	const UVisualLoggerUserSettings* VisLogSettings = GetDefault<UVisualLoggerUserSettings>();
	return TriState::Compute(FilteredCategories, [VisLogSettings](const FName CategoryName)
	{
		const FVisualLoggerCategoryDisplayState* State = VisLogSettings->FindCategoryDisplayState(CategoryName);
		return State != nullptr && State->bShouldRender;
	});
}

TSharedRef<SWidget> SLogCategoryFilter::BuildScalabilityMenu()
{
	// Build a checkbox row that reads / writes a UE.DebugDraw.* int CVar (0/1) directly.
	// CVars are the runtime contract for the DebugDraw module; the menu is a thin live editor over them - no UDeveloperSettings layer in this CL.
	auto BuildCVarToggleRow = [](const TCHAR* CVarName, FText Label, FText Tooltip)
	{
		return SNew(SBox)
		.Padding(FMargin(8.f, 4.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.ToolTipText(Tooltip)
				.IsChecked_Lambda([CVarName]()
					{
						const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName);
						return (CVar && CVar->GetInt() != 0) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([CVarName](const ECheckBoxState State)
					{
						if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName))
						{
							CVar->SetWithCurrentPriority(State == ECheckBoxState::Checked ? 1 : 0);
						}
					})
			]
			+ SHorizontalBox::Slot()
			.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.ToolTipText(Tooltip)
			]
		];
	};

	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/false, /*InCommandList=*/nullptr);
	MenuBuilder.BeginSection(TEXT("Scalability"), LOCTEXT("ScalabilityMenuSection", "Visual log debug shape"));
	{
		MenuBuilder.AddWidget(
			BuildCVarToggleRow(DebugDraw::CVarNames::TransparencyEnabled,
				LOCTEXT("TransparencyEnabled", "Transparency Enabled"),
				LOCTEXT("TransparencyEnabledTooltip", "When on (default), VLog shapes honor their submitted alpha and use the translucent render passes.\n"
					"Disable to clamp every submitted alpha to 255 - skips the translucent sort + draw at the cost of fully-opaque shapes.\n"
					"Mirrors UE.DebugDraw.TransparencyEnabled CVar.")),
			FText::GetEmpty(), /*bInNoIndent=*/true);

		MenuBuilder.AddWidget(
			BuildCVarToggleRow(DebugDraw::CVarNames::WorldDepthEnabled,
				LOCTEXT("WorldDepth", "World Depth Enabled"),
				LOCTEXT("WorldDepthTooltip", "Honor world depth for occluded shapes.\n"
				"Disable to skip the scene-depth-copy pass and render every shape on top.\n"
				"Mirrors UE.DebugDraw.WorldDepthEnabled.")),
			FText::GetEmpty(), /*bInNoIndent=*/true);

		MenuBuilder.AddWidget(
			BuildCVarToggleRow(DebugDraw::CVarNames::SolidOutline,
				LOCTEXT("SolidOutline", "Solid Outline"),
				LOCTEXT("SolidOutlineTooltip", "Draw the wireframe outline on top of Solid* shapes.\n"
					"Disable to save line entries in solid-heavy scenes.\n"
					"Mirrors UE.DebugDraw.SolidOutline.")),
			FText::GetEmpty(), /*bInNoIndent=*/true);

		// Segment multiplier slider: linear multiplier on the segment count of every curved shape (sphere, cylinder, capsule, cone, circle, and Solid* variants).
		// Apply happens on every drag tick via OnValueChanged so the user gets immediate visual feedback while scrubbing.
		// Slider range mirrors the soft bounds the runtime uses (see DebugDrawModule.cpp::ScaleSegments); the CVar itself accepts any float, so console users can go outside the slider's range.
		constexpr float SegmentMultiplierSliderMin = 0.25f;
		constexpr float SegmentMultiplierSliderMax = 2.0f;
		constexpr float SegmentMultiplierSliderDelta = 0.05f;
		constexpr float SegmentMultiplierRowMinWidth = 220.f;
		constexpr float SegmentMultiplierRowVPadding = 4.f;
		constexpr float SegmentMultiplierRowHPadding = 8.f;
		MenuBuilder.AddWidget(
			SNew(SBox)
			.Padding(FMargin(SegmentMultiplierRowHPadding, SegmentMultiplierRowVPadding))
			.MinDesiredWidth(SegmentMultiplierRowMinWidth)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 0.f, SegmentMultiplierRowHPadding, 0.f))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SegmentMultiplier", "Segment Multiplier"))
					.ToolTipText(LOCTEXT("SegmentMultiplierTooltip", "Multiplier applied to the segment count of every curved debug shape.\n"
						"Mirrors UE.DebugDraw.SegmentMultiplier."))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(SSpinBox<float>)
					.MinValue(SegmentMultiplierSliderMin)
					.MaxValue(SegmentMultiplierSliderMax)
					.MinSliderValue(SegmentMultiplierSliderMin)
					.MaxSliderValue(SegmentMultiplierSliderMax)
					.Delta(SegmentMultiplierSliderDelta)
					.ToolTipText(LOCTEXT("SegmentMultiplierTooltip", "Multiplier applied to the segment count of every curved debug shape.\n"
						"Mirrors UE.DebugDraw.SegmentMultiplier."))
					.Value_Lambda([]()
						{
							const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(DebugDraw::CVarNames::SegmentMultiplier);
							return CVar ? CVar->GetFloat() : 1.0f;
						})
					.OnValueChanged_Lambda([](const float NewValue)
						{
							if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(DebugDraw::CVarNames::SegmentMultiplier))
							{
								CVar->SetWithCurrentPriority(NewValue);
							}
						})
				]
			],
			FText::GetEmpty(), /*bInNoIndent=*/true);
	}
	MenuBuilder.EndSection();

	MenuBuilder.AddMenuSeparator();
	MenuBuilder.AddMenuEntry(
		LOCTEXT("OpenSettings", "Open settings..."),
		LOCTEXT("OpenSettingsTooltip", "Open the Rewind Debugger Visual Log settings panel for the full settings surface."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda([]()
			{
				const URewindDebuggerVLogSettings* Settings = GetDefault<URewindDebuggerVLogSettings>();
				ISettingsModule& SettingsModule = FModuleManager::LoadModuleChecked<ISettingsModule>("Settings");
				SettingsModule.ShowViewer(Settings->GetContainerName(), Settings->GetCategoryName(), Settings->GetSectionName());
			})));

	return MenuBuilder.MakeWidget();
}

} // UE::RewindDebugger
#undef LOCTEXT_NAMESPACE
