// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LogCategoryVerbositySelector.h"

#include "Common/ProviderLock.h"
#include "Components/VerticalBox.h"
#include "Debug/DebugDrawShapeSink.h"
#include "DebugDrawCVarNames.h"
#include "Editor.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/IConsoleManager.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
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
#include "Styling/ToolBarStyle.h"
#include "Templates/Function.h"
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
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "RewindDebuggerVLog"

namespace UE::RewindDebugger
{

namespace LogCategoryFilterLayout
{
	// Each group (Recording / Display) is three compact columns: enable toggle | formatted-label toggle | verbosity combo.
	// The wide controls (title, "Filter by verbosity" cap toggle, "Apply verbosity" bulk menu) live in a super-header band above the table (see BuildGroupBand).
	constexpr float ToggleColumnWidth = 34.f;
	constexpr float LabelColumnWidth = 34.f;
	// Verbosity column widens to hold the combo when the cap is on, shrinks when off (nothing to show).
	// Group width on = 34 + 34 + 182 = 250; off = 34 + 34 + 82 = 150 - keeps the band text (~150 / ~250) aligned with the columns.
	constexpr float VerbosityColumnWidthOn = 182.f;
	constexpr float VerbosityColumnWidthOff = 82.f;

	// Floor so the toolbar's two checkboxes + Scalability / Settings menus do not overflow in the fresh / no-session state.
	constexpr float MinPanelWidth = 430.f;

	// Fixed height for a band panel's cap-toggle row so the panel height (and the title's y) stays constant whether or not the Apply-verbosity menu is shown.
	constexpr float BandControlRowHeight = 28.f;

	constexpr float TriStateUnderlineHeight = 2.f;
	constexpr float TriStateUnderlineWidth = 18.f;
	constexpr float ScrollbarAllowance = 18.f;

	constexpr float HeaderIconSize = 16.f;

	// Subtle warm / cool wash drawn on top of the Recording / Display group columns so the two banks read as distinct regions.
	// Alpha is 0.12 (not 0.10): the wash sits over the opaque row NormalBrush, so it needs a touch more to register while staying subtle.
	static const FLinearColor RecordingGroupTint(0.89f, 0.55f, 0.35f, 0.12f);
	static const FLinearColor DisplayGroupTint(0.27f, 0.58f, 0.92f, 0.12f);
	// 1px vertical group-boundary divider spanning the band + rows.
	static const FLinearColor GroupDividerColor(1.f, 1.f, 1.f, 0.07f);
}

namespace ColumnIds
{
	static const FName Category("Category");
	static const FName RecordingToggle("RecordingToggle");
	static const FName RecordingLabel("RecordingLabel");
	static const FName RecordingVerbosity("RecordingVerbosity");
	static const FName DisplayToggle("DisplayToggle");
	static const FName DisplayLabel("DisplayLabel");
	static const FName DisplayVerbosity("DisplayVerbosity");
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

namespace Private
{
	/**
	 * Build a PackedState via Mutate, optionally project the same bit change into the cumulative local mirror, and ship one FVisualLoggerPerCategoryFilterCommandMessage at Manager/Address.
	 * Mutate is invoked twice when MirrorData is non-null (once on NewState, once on the mirror entry) so callers express the bit change once instead of duplicating it across NewState and Stored.
	 * Pass MirrorData=nullptr for server-authoritative paths (e.g. SetCategoryRecordingVerbosity) that must wait for the remote echo before reflecting the change locally.
	 */
	static void SendPerCategoryCommand(
		TraceBasedDebuggers::FRemoteSessionsManager& Manager,
		const FMessageAddress& Address,
		FVLogExtensionSessionData* MirrorData,
		const FName CategoryName,
		const uint16 FieldMask,
		TFunctionRef<void(VisualLogger::FCategoryFilterPackedState&)> Mutate)
	{
		VisualLogger::FCategoryFilterPackedState NewState(0);
		Mutate(NewState);

		if (MirrorData)
		{
			uint32& StoredWord = MirrorData->VisualLoggerCategoryFiltersByName.FindOrAdd(CategoryName);
			VisualLogger::FCategoryFilterPackedState Stored(StoredWord);
			Mutate(Stored);
			StoredWord = Stored.Word;
		}

		FVisualLoggerPerCategoryFilterCommandMessage Command;
		Command.Payload.CategoryName = CategoryName;
		Command.Payload.PackedState = NewState.Word;
		Command.FieldMask = FieldMask;
		Manager.SendCommand(Address, Command);
	}
} // namespace Private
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
	const float RecordingWidth = bRecordingColumnsVisible ? GetRecordingGroupWidth() : 0.f;
	const float ColumnsWidth = CategoryColumnWidth + RecordingWidth + GetDisplayGroupWidth() + ScrollbarAllowance;

	return FOptionalSize(FMath::Max(ColumnsWidth, MinPanelWidth));
}

float SLogCategoryFilter::GetRecordingVerbosityColumnWidth() const
{
	using namespace LogCategoryFilterLayout;
	return bUsingVerbosityFilterWhenRecording ? VerbosityColumnWidthOn : VerbosityColumnWidthOff;
}

float SLogCategoryFilter::GetDisplayVerbosityColumnWidth() const
{
	using namespace LogCategoryFilterLayout;
#if UE_DEBUG_RENDERING_ENABLED
	const bool bDisplayCap = FVisualLogger::IsUsingVerbosityFilterWhenRendering();
#else
	const bool bDisplayCap = true;
#endif
	return bDisplayCap ? VerbosityColumnWidthOn : VerbosityColumnWidthOff;
}

float SLogCategoryFilter::GetRecordingGroupWidth() const
{
	using namespace LogCategoryFilterLayout;
	return ToggleColumnWidth + LabelColumnWidth + GetRecordingVerbosityColumnWidth();
}

float SLogCategoryFilter::GetDisplayGroupWidth() const
{
	using namespace LogCategoryFilterLayout;
	return ToggleColumnWidth + LabelColumnWidth + GetDisplayVerbosityColumnWidth();
}

float SLogCategoryFilter::GetDisplayBandWidth() const
{
	// The Display group is rightmost: its background fills all remaining panel width so it reaches the edge past the columns - covering the scrollbar strip and any MinPanelWidth floor slack.
	const float PanelWidth = GetTotalWidth().Get();
	const float LeftWidth = CategoryColumnWidth + (bRecordingColumnsVisible ? GetRecordingGroupWidth() : 0.f);
	return FMath::Max(GetDisplayGroupWidth(), PanelWidth - LeftWidth);
}

TSharedRef<SWidget> SLogCategoryFilter::BuildContent()
{
	MeasureCategoryColumnWidth();

	HeaderRowStyle = FAppStyle::Get().GetWidgetStyle<FHeaderRowStyle>("TableView.Header");
	HeaderRowStyle.BackgroundBrush = HeaderRowStyle.ColumnStyle.NormalBrush;
	HeaderRowStyle.SplitterHandleSize = 0.f;
	HeaderRowStyle.HorizontalSeparatorBrush = static_cast<FSlateBrush>(FSlateNoResource());
	HeaderRowStyle.HorizontalSeparatorThickness = 0.f;

	RowStyle = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("ComboBox.Row");
	RowStyle.SetEvenRowBackgroundBrush(HeaderRowStyle.ColumnStyle.NormalBrush);
	RowStyle.SetOddRowBackgroundBrush(HeaderRowStyle.ColumnStyle.NormalBrush);

	BuildHeaderRow();
	BuildSwitcher();

	RefreshCategoryList();

	// Recording columns start hidden: there is no remote session at construction. ApplyDebuggerData reveals them once the remote reports recording support.
	SetRecordingColumnVisibility(false);

	// Both column banks stay visible regardless of their "Filter by verbosity" cap: the per-category enable bit (bShouldRecord / bShouldRender) still gates
	// output when the cap is off, so the enable checkbox and label column remain meaningful.
	// When the cap is off the verbosity combo hides and the verbosity column shrinks
	// (see GetRecordingVerbosityColumnWidth / GetDisplayVerbosityColumnWidth and the IsComboVisible arg to MakeComboCell).
	// Recording columns additionally hide entirely when the remote has no recording support - there is nothing to configure without a session.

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

		// Timeout banner and toolbar sit outside the switcher: they are session-independent (local / global controls), so only the category list below waits on a remote session.
		// Timeout banner: shown only when the snapshot watchdog (TickSnapshotTimeout) fired without a response.
		// Visibility is bound to the per-session bSnapshotTimedOut flag so the banner disappears automatically
		// if a delayed-but-not-lost response eventually lands (the response handler clears the flag).
		// Clicking Retry re-runs SyncVerbosityLevels which re-stamps SnapshotRequestTimeSeconds and re-arms the watchdog.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 3.f, 0.f, 0.f))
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
				.Text(LOCTEXT("RemoteFilterTimedOut"
					, "Remote did not respond to the VLog filter request. The remote process may have been built without UE_DEBUG_RECORDING_ENABLED. Display-side filters still work."))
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
		.Padding(FMargin(0.f, 3.f))
		[
			BuildToolbarRow()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			Switcher.ToSharedRef()
		]
	];
}

TSharedRef<SWidget> SLogCategoryFilter::MakeBulkVerbosityMenuButton(const FText& InTooltipText, TFunction<void(ELogVerbosity::Type)> OnPick, TAttribute<bool> bIsEnabled)
{
	// Build a bulk-apply verbosity picker: the dropdown lists every user-selectable verbosity (Error..VeryVerbose) and invokes OnPick(verb) on selection.
	// Used in the Recording and Display group-band panels to push a verbosity into the enabled filtered rows.
	//
	// Action-menu semantics: this is an apply-on-pick control, not a state display, so it must NOT remember a selection.
	// SComboBox otherwise suppresses a re-pick of the already-selected value (SListView single-select dedup -> no OnSelectionChanged),
	// which would silently skip categories enabled since the last apply. We clear the selection after every pick so any pick - same value or not - fires.
	// bIsEnabled: recording-side callers pass the session-ready predicate; display-side keeps the permissive default.
	const FSlateFontInfo BoldFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);
	using FVerbosityComboBox = SComboBox<TSharedPtr<ELogVerbosity::Type>>;

	// Populated after construction so the OnSelectionChanged lambda can clear the combo's own selection (breaks the re-pick dedup).
	const TSharedRef<TWeakPtr<FVerbosityComboBox>> WeakComboHolder = MakeShared<TWeakPtr<FVerbosityComboBox>>();

	const TSharedRef<FVerbosityComboBox> ComboBox = SNew(FVerbosityComboBox)
		.IsEnabled(bIsEnabled)
		.ToolTipText(InTooltipText)
		.OptionsSource(&VerbosityOptions)
		.OnGenerateWidget_Lambda([](TSharedPtr<ELogVerbosity::Type> InOption)
			{
				return SNew(STextBlock)
					.Text(GetVerbosityAsText(*InOption))
					.ColorAndOpacity(GetVerbosityColor(*InOption))
					.Font(GetVerbosityFont(*InOption));
			})
		.OnSelectionChanged_Lambda([OnPick = MoveTemp(OnPick), WeakComboHolder](TSharedPtr<ELogVerbosity::Type> InNewValue, ESelectInfo::Type)
			{
				if (InNewValue)
				{
					OnPick(*InNewValue);
					// Clear so the next pick - even the same verbosity - is a fresh selection and fires again
					// (re-applying after enabling more categories). Clearing re-enters with a null value, which the guard above ignores.
					if (const TSharedPtr<FVerbosityComboBox> Combo = WeakComboHolder->Pin())
					{
						Combo->ClearSelection();
					}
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

	*WeakComboHolder = ComboBox;
	return ComboBox;
}

void SLogCategoryFilter::BuildHeaderRow()
{
	using namespace LogCategoryFilterLayout;

	const FSlateFontInfo BoldFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	// Header toggle: stacked [icon] + [colored underline bar] inside an SCheckBox.
	// The icon's opacity and the underline's color follow the tri-state for redundant visual encoding
	// (color alone would be poor for color-blind users; opacity supplements it).
	auto MakeToggle = [this](
		const FSlateBrush* IconBrush,
		const FText& InTooltipText,
		TFunction<ECategoryGroupState()> StateGetter,
		TFunction<void(bool)> Setter,
		TAttribute<bool> bIsEnabled = TAttribute<bool>(true)) -> TSharedRef<SWidget>
		{
			// bIsEnabled: recording toggles pass the session-ready gate; permissive default for display.
			// SButton, not a checkbox: a checkbox collapses the Mixed tri-state onto unchecked chrome. Tri-state = icon opacity + colored underline below.
			return SNew(SButton)
				.IsEnabled(bIsEnabled)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(2.f, 1.f))
				.ToolTipText(InTooltipText)
				.OnClicked(FOnClicked::CreateSPLambda(this, [StateGetter, Setter]()
					{
						Setter(StateGetter() != ECategoryGroupState::AllOn);
						return FReply::Handled();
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
	// ManualWidth + SizeMode::Manual is the only column-width path SHeaderRow exposes that accepts a TAttribute<float> rather than a raw TOptional<float>;
	// the attribute is re-read on every ArrangeChildren pass.
	// MeasureCategoryColumnWidth bumps CategoryColumnWidth as new categories are discovered;
	// an Invalidate(EInvalidateWidgetReason::Layout) on the header row triggers the relayout that picks up the new value.
	// Manual size mode normally lets the user drag a splitter handle to resize the column - we set HeaderRowStyle.SplitterHandleSize = 0.f earlier
	// so the handle has no hit area; the column is effectively non-resizable from the user's perspective.
	.ManualWidth(TAttribute<float>::CreateLambda([this]() { return CategoryColumnWidth; }))
	// Padding aligned with the row outer Padding(5, 2) declared on SMultiColumnTableRow below; matches the +5 px x-offset of row text
	// so the header "Category" word lines up with each row's category name.
	.HeaderContentPadding(FMargin(5.f, 5.f))
	[
		SNew(STextBlock)
		.Text(LOCTEXT("CategoryColumnLabel", "Category"))
		.Font(BoldFont)
	]

	// Recording group: three compact columns (enable toggle | formatted-label toggle | verbosity combo).
	// The wide title / "Filter by verbosity" cap toggle / bulk "Apply..." menu live in the super-header band above the table (BuildGroupBand).
	+ SHeaderRow::Column(ColumnIds::RecordingToggle)
	.FixedWidth(ToggleColumnWidth)
	.HeaderContentPadding(FMargin(2.f, 3.f))
	.HAlignHeader(HAlign_Center)
	.HAlignCell(HAlign_Center)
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
				},
			// Session-ready gate; without it a click with no session would persist settings without propagating to the remote or the optimistic mirror.
			TAttribute<bool>::CreateLambda([this]()
				{
					return CanChangeCategoryVerbosity(NAME_None);
				}))
	]

	// Recording formatted-label toggle. VAlignHeader(Bottom) keeps the T icon aligned with the enable / eye icons.
	+ SHeaderRow::Column(ColumnIds::RecordingLabel)
	.FixedWidth(LabelColumnWidth)
	.HeaderContentPadding(FMargin(2.f, 3.f))
	.HAlignHeader(HAlign_Center)
	.VAlignHeader(VAlign_Bottom)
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
				},
			TAttribute<bool>::CreateLambda([this]()
				{
					return CanChangeCategoryVerbosity(NAME_None);
				}))
	]

	// Recording verbosity combo column. Header is a small subdued "Verbosity" label; column + label shrink-collapse when the cap is off.
	+ SHeaderRow::Column(ColumnIds::RecordingVerbosity)
	.ManualWidth(TAttribute<float>::CreateLambda([this]() { return GetRecordingVerbosityColumnWidth(); }))
	.HeaderContentPadding(FMargin(6.f, 3.f))
	.VAlignHeader(VAlign_Bottom)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("VerbosityColumnLabel", "Verbosity"))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]() { return bUsingVerbosityFilterWhenRecording ? EVisibility::Visible : EVisibility::Collapsed; }))
	]

	// Display group: same three compact columns.
	+ SHeaderRow::Column(ColumnIds::DisplayToggle)
	.FixedWidth(ToggleColumnWidth)
	.HeaderContentPadding(FMargin(2.f, 3.f))
	.HAlignHeader(HAlign_Center)
	.HAlignCell(HAlign_Center)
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

	// Display formatted-label toggle.
	+ SHeaderRow::Column(ColumnIds::DisplayLabel)
	.FixedWidth(LabelColumnWidth)
	.HeaderContentPadding(FMargin(2.f, 3.f))
	.HAlignHeader(HAlign_Center)
	.VAlignHeader(VAlign_Bottom)
	.HAlignCell(HAlign_Center)
	[
		MakeToggle(
			FAppStyle::GetBrush("Icons.TextEditor"),
			LOCTEXT("DisplayLabelColumnTooltip", "Display: per-category formatted-label render gate. Click to toggle for every filtered category."),
			[this]()
				{
					return ComputeFilteredDisplayLabelTriState();
				},
			[this](const bool bEnable)
				{
					SetAllFilteredShouldRenderLabel(bEnable);
				})
	]

	// Display verbosity combo column.
	+ SHeaderRow::Column(ColumnIds::DisplayVerbosity)
	.ManualWidth(TAttribute<float>::CreateLambda([this]() { return GetDisplayVerbosityColumnWidth(); }))
	.HeaderContentPadding(FMargin(6.f, 3.f))
	.VAlignHeader(VAlign_Bottom)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("VerbosityColumnLabel", "Verbosity"))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.Visibility(TAttribute<EVisibility>::CreateLambda([]()
			{
#if UE_DEBUG_RENDERING_ENABLED
				const bool bCap = FVisualLogger::IsUsingVerbosityFilterWhenRendering();
#else
				const bool bCap = true;
#endif
				return bCap ? EVisibility::Visible : EVisibility::Collapsed;
			}))
	];
}

TSharedRef<SWidget> SLogCategoryFilter::BuildGroupBand()
{
	using namespace LogCategoryFilterLayout;

	const FSlateFontInfo BoldFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	// One group panel: a 1px left-edge divider (lines up with the table divider below) + a tinted SBorder holding the title and the cap toggle + bulk-apply menu.
	auto MakeGroupPanel = [this, BoldFont](
		const FLinearColor& Tint,
		const FText& Title,
		const TSharedRef<SWidget>& CapToggle,
		const TSharedRef<SWidget>& BulkMenu) -> TSharedRef<SWidget>
		{
			return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(1.f)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("WhiteBrush"))
					.ColorAndOpacity(GroupDividerColor)
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(Tint)
				.Padding(FMargin(6.f, 3.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(Title)
						.Font(BoldFont)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						// Fixed-height row: collapsing the Apply-verbosity menu must not change the panel height, or the title above would shift.
						SNew(SBox)
						.MinDesiredHeight(BandControlRowHeight)
						.VAlign(VAlign_Center)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
							[
								CapToggle
							]
							+ SHorizontalBox::Slot()
							.FillWidth(1.f)
							.VAlign(VAlign_Center)
							[
								BulkMenu
							]
						]
					]
				]
			];
		};

	// Recording cap toggle: remote-authoritative bUsingVerbosityFilterWhenRecording.
	const TSharedRef<SWidget> RecordingCapToggle = SNew(SCheckBox)
		.ToolTipText(LOCTEXT("RecordingVerbosityCapTooltip", "Cap recording by the per-category verbosity level. When off, only the per-category record gate applies."))
		.IsEnabled(TAttribute<bool>::CreateLambda([this]() { return CanChangeCategoryVerbosity(NAME_None); }))
		.IsChecked_Lambda([this]() { return bUsingVerbosityFilterWhenRecording ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([this](const ECheckBoxState InState)
			{
				SetUseVerbosityLevelFiltering(InState == ECheckBoxState::Checked);
				// Re-read the ManualWidth (columns) and the band widths so both shrink / grow with the cap.
				if (HeaderRow.IsValid())
				{
					HeaderRow->Invalidate(EInvalidateWidgetReason::Layout);
				}
				Invalidate(EInvalidateWidgetReason::Layout);
			})
		[
			SNew(STextBlock)
			.Text(LOCTEXT("FilterByVerbosityLabel", "Filter by verbosity"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];

	const TSharedRef<SWidget> RecordingBulkMenu = SNew(SBox)
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]() { return bUsingVerbosityFilterWhenRecording ? EVisibility::Visible : EVisibility::Collapsed; }))
		[
			MakeBulkVerbosityMenuButton(
				LOCTEXT("BulkRecordingVerbosityTooltip", "Apply a recording verbosity to the enabled categories in the filtered list.\nDisabled categories keep their own verbosity."),
				[this](const ELogVerbosity::Type InVerbosity)
					{
						ApplyBulkRecordingVerbosity(InVerbosity);
					},
				TAttribute<bool>::CreateLambda([this]()
					{
						return CanChangeCategoryVerbosity(NAME_None);
					}))
		];

	// Display cap toggle: local-authoritative UVisualLoggerUserSettings. Only present when debug rendering is compiled in.
#if UE_DEBUG_RENDERING_ENABLED
	const TSharedRef<SWidget> DisplayCapToggle = SNew(SCheckBox)
		.ToolTipText(LOCTEXT("DisplayVerbosityCapTooltip", "Cap display by the per-category verbosity level. When off, only the per-category render gate applies.\nLocal toggle - does not affect the remote recording session."))
		.IsChecked_Lambda([]() { return FVisualLogger::IsUsingVerbosityFilterWhenRendering() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([this](const ECheckBoxState InState)
			{
				AutoRTFM::UnreachableIfClosed();
				GetMutableDefault<UVisualLoggerUserSettings>()->SetUseVerbosityFilterWhenRendering(InState == ECheckBoxState::Checked);
				if (HeaderRow.IsValid())
				{
					HeaderRow->Invalidate(EInvalidateWidgetReason::Layout);
				}
				Invalidate(EInvalidateWidgetReason::Layout);
			})
		[
			SNew(STextBlock)
			.Text(LOCTEXT("FilterByVerbosityLabel", "Filter by verbosity"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
#else
	const TSharedRef<SWidget> DisplayCapToggle = SNullWidget::NullWidget;
#endif // UE_DEBUG_RENDERING_ENABLED

	const TSharedRef<SWidget> DisplayBulkMenu = SNew(SBox)
		.Visibility(TAttribute<EVisibility>::CreateLambda([]()
			{
#if UE_DEBUG_RENDERING_ENABLED
				const bool bCap = FVisualLogger::IsUsingVerbosityFilterWhenRendering();
#else
				const bool bCap = true;
#endif
				return bCap ? EVisibility::Visible : EVisibility::Collapsed;
			}))
		[
			MakeBulkVerbosityMenuButton(
				LOCTEXT("BulkDisplayVerbosityTooltip", "Apply a display verbosity to the enabled categories in the filtered list.\nDisabled categories keep their own verbosity."),
				[this](const ELogVerbosity::Type InVerbosity)
					{
						ApplyBulkRenderingVerbosity(InVerbosity);
					},
				TAttribute<bool>(true))
		];

	// Band widths mirror the columns: Category-width transparent spacer, then the Recording and Display group panels.
	return SNew(SHorizontalBox)

	+ SHorizontalBox::Slot()
	.AutoWidth()
	[
		SNew(SBox)
		.WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this]() { return FOptionalSize(CategoryColumnWidth); }))
	]

	+ SHorizontalBox::Slot()
	.AutoWidth()
	[
		SNew(SBox)
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]() { return bRecordingColumnsVisible ? EVisibility::Visible : EVisibility::Collapsed; }))
		.WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this]() { return FOptionalSize(GetRecordingGroupWidth()); }))
		[
			MakeGroupPanel(RecordingGroupTint, LOCTEXT("RecordingGroupTitle", "Recording"), RecordingCapToggle, RecordingBulkMenu)
		]
	]

	+ SHorizontalBox::Slot()
	.AutoWidth()
	[
		SNew(SBox)
		// Rightmost group: fill to the panel edge (see GetDisplayBandWidth) so the table reads full-width past the columns.
		.WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this]() { return FOptionalSize(GetDisplayBandWidth()); }))
		[
			MakeGroupPanel(DisplayGroupTint, LOCTEXT("DisplayGroupTitle", "Display"), DisplayCapToggle, DisplayBulkMenu)
		]
	];
}

TSharedRef<SWidget> SLogCategoryFilter::BuildToolbarRow()
{
	// HeightOverride forces the row max so SClippingHorizontalBox's Y=0 geometry override fills the row instead of anchoring smaller content to the top.
	// Derived from the toolbar style so a style change automatically propagates.
	const FToolBarStyle& SlimToolBarStyle = FAppStyle::Get().GetWidgetStyle<FToolBarStyle>("SlimToolBar");
	const float ToolbarItemHeight = SlimToolBarStyle.IconSize.Y + SlimToolBarStyle.ButtonStyle.NormalPadding.Top + SlimToolBarStyle.ButtonStyle.NormalPadding.Bottom;
	auto MakeLabeledCheckboxItem = [ToolbarItemHeight](
		const FText& Label,
		const FText& Tooltip,
		TFunction<bool()> IsChecked,
		TFunction<void(bool)> OnChanged) -> TSharedRef<SWidget>
	{
		return SNew(SBox)
		.HeightOverride(ToolbarItemHeight)
		.VAlign(VAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(2.f, 0.f))
			[
				SNew(SCheckBox)
				.ToolTipText(Tooltip)
				.IsChecked_Lambda([IsChecked]()
				{
					return IsChecked() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([OnChanged](const ECheckBoxState InCheckBoxState)
				{
					OnChanged(InCheckBoxState == ECheckBoxState::Checked);
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(2.f, 0.f, 8.f, 0.f))
			[
				SNew(STextBlock)
				.Text(Label)
				.ToolTipText(Tooltip)
			]
		];
	};

	// Slim toolbar with auto-overflow: lower ClippingPriority spills first into the wrap-button popup.
	FSlimHorizontalToolBarBuilder ToolBarBuilder(TSharedPtr<const FUICommandList>(), FMultiBoxCustomization::None);
	ToolBarBuilder.SetAllowWrapButton(true);
	ToolBarBuilder.SetLabelVisibility(EVisibility::Collapsed);

	const FMenuEntryStyleParams StyleParams;

	auto AddCheckboxItem = [&](
		const FText& Label,
		const FText& Tooltip,
		TFunction<bool()> IsChecked,
		TFunction<void(bool)> OnChanged,
		const FMenuEntryResizeParams& ResizeParams)
	{
		ToolBarBuilder.AddWidget(
			MakeLabeledCheckboxItem(Label, Tooltip, MoveTemp(IsChecked), MoveTemp(OnChanged)),
			StyleParams,
			NAME_None,
			/*bSearchable*/ false,
			FNewMenuDelegate(),
			TAttribute<EVisibility>(),
			ResizeParams);
	};

#if UE_DEBUG_RENDERING_ENABLED
	// Gates FRewindDebuggerVLog::AddLogEntries on track-tree selection (UE_DEBUG_RENDERING_ENABLED, not UE_DEBUG_RECORDING_ENABLED).
	{
		FMenuEntryResizeParams ResizeParams;
		ResizeParams.ClippingPriority = 20;
		AddCheckboxItem(
			LOCTEXT("SelectedObjectsOnly", "Selected Objects Only"),
			LOCTEXT("SelectedObjectsOnlyTooltip", "When on (default), only shapes and HUD log lines whose owner is selected in the track tree are shown.\n"
				"An owner that redirects its visual logs to another object counts as selected in both directions.\n"
				"Selecting a pawn shows what is logged against its controller, and selecting an actor shows what its components logged.\n"
				"Disable to show every VLog entry regardless of selection.\n"
				"Persists across editor sessions."),
			[]()
				{
					return URewindDebuggerVLogSettings::Get()->bSelectedObjectsOnly;
				},
			[](const bool bChecked)
				{
					LogCategoryFilterSettings::WriteSetting(&URewindDebuggerVLogSettings::bSelectedObjectsOnly, bChecked);
				},
			ResizeParams);
	}

	// HUD log-line toggle: gates the top-left FVisualLogLine text block in both trace-replay and live PIE echo paths.
	{
		FMenuEntryResizeParams ResizeParams;
		ResizeParams.ClippingPriority = 10; // First of the checkbox group to spill.
		AddCheckboxItem(
			LOCTEXT("ShowHUDLogLines", "Show HUD Log Lines"),
			LOCTEXT("ShowHUDLogLinesTooltip", "Draw VLog log line entries as a HUD text block.\n"
				"World-space shape primitives and per-shape descriptions are not affected.\n"
				"Persists across editor sessions."),
			[]()
				{
					return URewindDebuggerVLogSettings::Get()->bDrawLogEntriesOnHUD;
				},
			[](const bool bChecked)
				{
					LogCategoryFilterSettings::WriteSetting(&URewindDebuggerVLogSettings::bDrawLogEntriesOnHUD, bChecked);
				},
			ResizeParams);
	}
#endif // UE_DEBUG_RENDERING_ENABLED

	// Stretch spacer: absorbs leftover width so the scalability button stays glued to the right edge when the toolbar is wider than its content.
	{
		FMenuEntryStyleParams SpacerStyleParams;
		SpacerStyleParams.bNoIndent = true;
		SpacerStyleParams.SizeRule = FSizeParam::SizeRule_Stretch;
		SpacerStyleParams.FillSize = 1.0f;

		FMenuEntryResizeParams ResizeParams;
		ResizeParams.AllowClipping = false;
		ResizeParams.VisibleInOverflow = false;

		ToolBarBuilder.AddWidget(
			SNew(SSpacer),
			SpacerStyleParams,
			NAME_None,
			/*bSearchable*/ false,
			FNewMenuDelegate(),
			TAttribute<EVisibility>(),
			ResizeParams);
	}

	// Scalability submenu: first to spill into the overflow popup.
	// AddComboButton (not AddWidget) so the entry renders as an inline submenu in the overflow menu, matching CreatePerformanceAndScalabilitySubmenu's behavior in the level viewport.
	// bSimpleComboBox MUST be false here: SToolBarComboButtonBlock skips both icon and label construction when true (see SToolBarComboButtonBlock.cpp:105), rendering the button as empty.
	{
		FMenuEntryResizeParams ResizeParams;
		ResizeParams.ClippingPriority = 0;
		ToolBarBuilder.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateSP(this, &SLogCategoryFilter::BuildScalabilityMenu),
			LOCTEXT("ScalabilityMenuLabel", "Scalability"),
			LOCTEXT("ScalabilityMenuTooltip", "Debug-shape scalability options."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Scalability"),
			/*bInSimpleComboBox*/ false,
			NAME_None,
			TAttribute<EVisibility>(),
			TAttribute<FText>(),
			TAttribute<EMenuPlacement>(),
			EUserInterfaceActionType::Button,
			ResizeParams);
	}

	// Settings submenu (gear icon): adjacent to Scalability, opens the related-settings menu.
	// Icon mirrors the level-viewport Settings submenu (LevelEditorSubmenus::CreateSettingsSubmenu) so the affordance reads as the standard "settings" gear users already know.
	// Both combo buttons render icon-only via the builder-level SetLabelVisibility(Collapsed) earlier in this function; the canonical "Settings" label is kept for the wrap-button overflow popup and the multibox search-element registration.
	// ClippingPriority = -1 puts Settings before Scalability in the spill order -- Settings is a one-shot navigation that can fold first without impeding workflows, while Scalability hosts live CVars users adjust repeatedly.
	{
		FMenuEntryResizeParams ResizeParams;
		ResizeParams.ClippingPriority = -1;
		ToolBarBuilder.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateSP(this, &SLogCategoryFilter::BuildSettingsMenu),
			LOCTEXT("SettingsMenuLabel", "Settings"),
			LOCTEXT("SettingsMenuTooltip", "Open related Visual Logger / Rewind Debugger settings panels."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.GameSettings"),
			/*bInSimpleComboBox*/ false,
			NAME_None,
			TAttribute<EVisibility>(),
			/*InToolbarLabelOverride*/ TAttribute<FText>(),
			TAttribute<EMenuPlacement>(),
			EUserInterfaceActionType::Button,
			ResizeParams);
	}

	return ToolBarBuilder.MakeWidget();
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

	// Slot 1 - Ready state: category list only (the banner and toolbar live in the outer layout so they stay visible in every switcher state).
	+ SWidgetSwitcher::Slot()
	[
		SNew(SVerticalBox)

		// Super-header band: per-group title + "Filter by verbosity" cap toggle + "Apply..." bulk menu, aligned to the columns below.
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BuildGroupBand()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			// Group-tint wash + vertical group-boundary dividers: a single HitTestInvisible overlay on top of the table so each group reads as one uniform region
			// (a per-cell tint would break into rectangles across row padding and be occluded by the opaque row NormalBrush).
			// Each group leads with a 1px divider inside its own width, so the band panels and the table dividers line up into one continuous vertical line per boundary.
			SNew(SOverlay)

			+ SOverlay::Slot()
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

			+ SOverlay::Slot()
			[
				SNew(SHorizontalBox)
				.Visibility(EVisibility::HitTestInvisible)

				// Category column: untinted transparent spacer.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this]() { return FOptionalSize(CategoryColumnWidth); }))
				]

				// Recording group: 1px left-edge divider + tint band; collapses with the recording columns.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.Visibility(TAttribute<EVisibility>::CreateLambda([this]() { return bRecordingColumnsVisible ? EVisibility::HitTestInvisible : EVisibility::Collapsed; }))
					.WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this]()
						{
							return FOptionalSize(bRecordingColumnsVisible ? GetRecordingGroupWidth() : 0.f);
						}))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SBox)
							.WidthOverride(1.f)
							[
								SNew(SImage)
								.Image(FAppStyle::Get().GetBrush("WhiteBrush"))
								.ColorAndOpacity(LogCategoryFilterLayout::GroupDividerColor)
							]
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SNew(SImage)
							.Image(FAppStyle::Get().GetBrush("WhiteBrush"))
							.ColorAndOpacity(LogCategoryFilterLayout::RecordingGroupTint)
						]
					]
				]

				// Display group: 1px left-edge divider + tint band.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					// Rightmost group: fill to the panel edge (see GetDisplayBandWidth) so the table reads full-width past the columns.
					.WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this]() { return FOptionalSize(GetDisplayBandWidth()); }))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SBox)
							.WidthOverride(1.f)
							[
								SNew(SImage)
								.Image(FAppStyle::Get().GetBrush("WhiteBrush"))
								.ColorAndOpacity(LogCategoryFilterLayout::GroupDividerColor)
							]
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SNew(SImage)
							.Image(FAppStyle::Get().GetBrush("WhiteBrush"))
							.ColorAndOpacity(LogCategoryFilterLayout::DisplayGroupTint)
						]
					]
				]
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
			.Text(LOCTEXT("NoRemoteSessionConnected", "No remote session connected.\nConnect to a remote session or open a trace file to manage category filters."))
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
	];
}

// Enable/Disable checkbox cell for a group's toggle column; centered to line up with the header icon above it.
static TSharedRef<SWidget> MakeEnableCheckboxCell(
	const TFunction<bool()>& GetIsEnabled,
	const TFunction<void(bool)>& SetIsEnabled,
	const TFunction<ELogVerbosity::Type()>& GetVerbosity,
	const TFunction<void(ELogVerbosity::Type)>& SetVerbosity,
	const TFunction<bool()>& IsCheckboxEnabled,
	const FText& ToolTip)
{
	return SNew(SBox)
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Center)
	[
		SNew(SCheckBox)
		.ToolTipText(ToolTip)
		// Bind as a dynamic getter, not the bare TFunction: passing a TFunction<bool()> straight to .IsEnabled would
		// collapse to a static true via TAttribute's value ctor + TFunction::operator bool (is-bound), so the predicate would never re-evaluate.
		.IsEnabled(TAttribute<bool>::CreateLambda([IsCheckboxEnabled]() { return IsCheckboxEnabled ? IsCheckboxEnabled() : true; }))
		.IsChecked_Lambda([GetIsEnabled]()
		{
			return GetIsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		})
		.OnCheckStateChanged_Lambda([GetVerbosity, SetVerbosity, SetIsEnabled](const ECheckBoxState InState)
		{
			// Toggle flips the enable bit only; preserves the stored verbosity across off/on cycles.
			// Fallback to All when stored verbosity is unusable (never picked, or NoLogging carried over from the pre-fix code).
			if (InState == ECheckBoxState::Checked)
			{
				const ELogVerbosity::Type Current = GetVerbosity();
				if (Current == ELogVerbosity::NoLogging || Current == UnknownVerbosity)
				{
					SetVerbosity(ELogVerbosity::All);
				}
				SetIsEnabled(true);
			}
			else
			{
				SetIsEnabled(false);
			}
		})
	];
}

// Verbosity picker cell for a group's verbosity column.
// The combo grays via IsComboEnabled (not-recording / snapshot-pending) and HIDES via IsComboVisible (verbosity cap off), letting the column shrink.
static TSharedRef<SWidget> MakeComboCell(
	const TArray<TSharedPtr<ELogVerbosity::Type>>& VerbosityOptions,
	const TFunction<ELogVerbosity::Type()>& GetVerbosity,
	const TFunction<void(ELogVerbosity::Type)>& SetVerbosity,
	const TFunction<bool()>& IsComboEnabled,
	const TFunction<bool()>& IsComboVisible,
	const FText& ToolTip)
{
	return SNew(SBox)
	.Padding(FMargin(2.f, 0.f, 6.f, 0.f))
	.VAlign(VAlign_Center)
	[
		SNew(SComboBox<TSharedPtr<ELogVerbosity::Type>>)
		.ToolTipText(ToolTip)
		// Dynamic getter (see MakeEnableCheckboxCell): a bare TFunction<bool()> collapses to static true, so the picker would never re-evaluate.
		.IsEnabled(TAttribute<bool>::CreateLambda([IsComboEnabled]() { return IsComboEnabled ? IsComboEnabled() : true; }))
		// Hidden (not grayed) when the group's verbosity cap is off, so the column can shrink to its cap-off width.
		.Visibility(TAttribute<EVisibility>::CreateLambda([IsComboVisible]() { return (!IsComboVisible || IsComboVisible()) ? EVisibility::Visible : EVisibility::Collapsed; }))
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
			// FillWidth wrapper so the combo button takes the full slot width regardless of the current text length.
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

/**
 * Build the per-row label-toggle cell shared by the RecordingLabel and DisplayLabel columns: a single SCheckBox wrapped in a centered SBox.
 * IsEnabled gates the checkbox (empty means always-enabled): RecordingLabel passes IsRecording + bSnapshotApplied + CanChange; DisplayLabel passes bShouldRender.
 */
static TSharedRef<SWidget> MakeLabelCheckboxCell(
	const FName CategoryName,
	const TFunction<bool()>& IsEnabled,
	const TFunction<bool(FName)>& Get,
	const TFunction<void(FName, bool)>& Set,
	const FText& ToolTip)
{
	return SNew(SBox)
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Center)
	[
		SNew(SCheckBox)
		.ToolTipText(ToolTip)
		.IsEnabled_Lambda([IsEnabled]()
		{
			return !IsEnabled || IsEnabled();
		})
		.IsChecked_Lambda([CategoryName, Get]()
		{
			return (Get && Get(CategoryName)) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		})
		.OnCheckStateChanged_Lambda([CategoryName, Set](const ECheckBoxState InState)
		{
			if (Set)
			{
				Set(CategoryName, InState == ECheckBoxState::Checked);
			}
		})
	];
}

class SLogCategoryFilterRow : public SMultiColumnTableRow<TSharedPtr<FLogCategoryFilterRow>>
{
public:
	SLATE_BEGIN_ARGS(SLogCategoryFilterRow) {}
		SLATE_ARGUMENT(TSharedPtr<FLogCategoryFilterRow>, Item)
		SLATE_ARGUMENT(TArray<TSharedPtr<ELogVerbosity::Type>>, VerbosityOptions)
		SLATE_ARGUMENT(TFunction<void(FName, ELogVerbosity::Type)>, OnSetRecordingVerbosity)
		// Decoupled from OnSetRecordingVerbosity so off/on cycles preserve the stored verbosity.
		SLATE_ARGUMENT(TFunction<void(FName, bool)>, OnSetShouldRecord)
		// Recording label column callbacks: remote-authoritative path, parallel to the verbosity callback above.
		SLATE_ARGUMENT(TFunction<void(FName, bool)>, OnSetRecordingLabel)
		SLATE_ARGUMENT(TFunction<bool(FName)>, GetRecordingLabel)
		// Display label column callbacks: local-authoritative (UVisualLoggerUserSettings), parallel to the recording-label callbacks above.
		SLATE_ARGUMENT(TFunction<void(FName, bool)>, OnSetDisplayLabel)
		SLATE_ARGUMENT(TFunction<bool(FName)>, GetDisplayLabel)
		// Race-prevention predicate: returns false when the session is mid-round-trip waiting on a remote response (FVLogExtensionSessionData::bPendingRefresh).
		// The recording cells AND this predicate into their IsEnabled gates so clicks during pending refresh don't queue contradictory commands.
		SLATE_ARGUMENT(TFunction<bool()>, CanChangeCategoryVerbosity)
		// Recording verbosity-filter mirror (remote-authoritative FVLogExtensionSessionData::bUsingVerbosityFilterWhenRecording).
		// Drives the verbosity combo's visibility (hidden when the cap is off); the enable + label bits apply regardless of the cap (see ShouldEmit).
		SLATE_ARGUMENT(TFunction<bool()>, RecordingVerbosityFilterActive)
		SLATE_STYLE_ARGUMENT(FTableRowStyle, RowStyle)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		Item = InArgs._Item;
		VerbosityOptions = InArgs._VerbosityOptions;
		OnSetRecordingVerbosity = InArgs._OnSetRecordingVerbosity;
		OnSetShouldRecord = InArgs._OnSetShouldRecord;
		OnSetRecordingLabel = InArgs._OnSetRecordingLabel;
		GetRecordingLabel = InArgs._GetRecordingLabel;
		OnSetDisplayLabel = InArgs._OnSetDisplayLabel;
		GetDisplayLabel = InArgs._GetDisplayLabel;
		CanChangeCategoryVerbosity = InArgs._CanChangeCategoryVerbosity;
		RecordingVerbosityFilterActive = InArgs._RecordingVerbosityFilterActive;

		SMultiColumnTableRow::Construct(
			SMultiColumnTableRow::FArguments()
			// Horizontally zero so cells align with their header columns (row padding would shift every cell right); the Category cell carries its own left indent.
			.Padding(FMargin(0, 2))
			.Style(InArgs._RowStyle),
			InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnId) override
	{
		const FName CategoryName = Item->CategoryName;

		if (InColumnId == ColumnIds::Category)
		{
			// +5 px left indent (the row's horizontal padding is now zero) to line up with the header's HeaderContentPadding(5, 5).
			return SNew(SBox)
				.Padding(FMargin(5.f, 0.f, 0.f, 0.f))
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromName(CategoryName))
					.ToolTipText(FText::FromName(CategoryName))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Font(FAppStyle::GetFontStyle("NormalFont"))
				];
		}

		if (InColumnId == ColumnIds::RecordingToggle || InColumnId == ColumnIds::RecordingVerbosity)
		{
			// Reads uncollapsed verbosity so the checkbox's on-toggle preserves the user's stored value.
			auto GetRecordingVerbosity = [Item = Item]()
			{
				return Item->GetStoredRecordingVerbosity();
			};

			auto SetRecordingVerbosity = [Item = Item, OnSet = OnSetRecordingVerbosity](const ELogVerbosity::Type InVerbosity)
			{
				// No optimistic local write - the row's verbosity is only updated once the server response arrives (via the Sync callback).
				if (OnSet)
				{
					OnSet(Item->CategoryName, InVerbosity);
				}
			};

			if (InColumnId == ColumnIds::RecordingToggle)
			{
				auto GetRecordingEnabled = [Item = Item]()
				{
					return Item->IsRecording();
				};

				auto SetRecordingEnabled = [Item = Item, OnSet = OnSetShouldRecord](const bool bShouldRecord)
				{
					if (OnSet)
					{
						OnSet(Item->CategoryName, bShouldRecord);
					}
				};

				auto IsCheckboxEnabled = [Item = Item, CanChange = CanChangeCategoryVerbosity]()
				{
					return Item->bSnapshotApplied && (!CanChange || CanChange());
				};

				return MakeEnableCheckboxCell(GetRecordingEnabled, SetRecordingEnabled, GetRecordingVerbosity, SetRecordingVerbosity, IsCheckboxEnabled, LOCTEXT("RecordingToggleCellTooltip", "Record this category."));
			}

			// RecordingVerbosity: combo grays when not recording or the snapshot is still pending; it HIDES (letting the column shrink) when the recording cap is off.
			// The CanChange predicate gates against bPendingRefresh so a pending response cannot be raced by a fresh per-row click.
			auto CategoryRecordingEnabled = [Item = Item, CanChange = CanChangeCategoryVerbosity]()
			{
				return Item->IsRecording() && Item->bSnapshotApplied && (!CanChange || CanChange());
			};

			return MakeComboCell(VerbosityOptions, GetRecordingVerbosity, SetRecordingVerbosity, CategoryRecordingEnabled, RecordingVerbosityFilterActive, LOCTEXT("RecordingVerbosityCellTooltip", "Recording verbosity cap for this category."));
		}

		if (InColumnId == ColumnIds::RecordingLabel)
		{
			// The label bit applies regardless of the verbosity cap (see ShouldEmit's bRecordLabel); gate only on recording + snapshot known + not mid-pending-refresh.
			return MakeLabelCheckboxCell(
				CategoryName,
				[Item = Item, CanChange = CanChangeCategoryVerbosity]() { return Item->IsRecording() && Item->bSnapshotApplied && (!CanChange || CanChange()); },
				GetRecordingLabel,
				OnSetRecordingLabel,
				LOCTEXT("RecordingLabelCellTooltip", "Capture the formatted text label when recording this category."));
		}

		if (InColumnId == ColumnIds::DisplayToggle || InColumnId == ColumnIds::DisplayVerbosity)
		{
			// Uncollapsed verbosity. UnknownVerbosity when no entry exists; on-toggle then assigns All.
			auto GetDisplayVerbosity = [CategoryName]()
			{
				if (const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName))
				{
					return State->GetRenderingMaxVerbosity();
				}
				return UnknownVerbosity;
			};

			auto SetDisplayVerbosity = [CategoryName](const ELogVerbosity::Type InVerbosity)
			{
				AutoRTFM::UnreachableIfClosed();
				GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryRenderingVerbosity(CategoryName, InVerbosity);
			};

			if (InColumnId == ColumnIds::DisplayToggle)
			{
				auto GetDisplayEnabled = [CategoryName]()
				{
					const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName);
					return State != nullptr && State->bShouldRender;
				};

				auto SetDisplayEnabled = [CategoryName](const bool bShouldRender)
				{
					AutoRTFM::UnreachableIfClosed();
					GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryShouldRender(CategoryName, bShouldRender);
				};

				auto IsDisplayCheckboxEnabled = []()
				{
					return true;
				};

				return MakeEnableCheckboxCell(GetDisplayEnabled, SetDisplayEnabled, GetDisplayVerbosity, SetDisplayVerbosity, IsDisplayCheckboxEnabled, LOCTEXT("DisplayToggleCellTooltip", "Render this category."));
			}

			// DisplayVerbosity: combo grays only when the category does not render; it HIDES when the display cap is off.
			auto CategoryDisplayEnabled = [CategoryName]()
			{
				const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName);
				return State != nullptr && State->bShouldRender;
			};

			return MakeComboCell(VerbosityOptions, GetDisplayVerbosity, SetDisplayVerbosity, CategoryDisplayEnabled,
				[]()
				{
#if UE_DEBUG_RENDERING_ENABLED
					return FVisualLogger::IsUsingVerbosityFilterWhenRendering();
#else
					return true;
#endif
				},
				LOCTEXT("DisplayVerbosityCellTooltip", "Display verbosity cap for this category."));
		}

		if (InColumnId == ColumnIds::DisplayLabel)
		{
			// Local-authoritative path (no remote round-trip); label is live only while the category renders - it rides the shape, so it is moot when render is off.
			return MakeLabelCheckboxCell(
				CategoryName,
				[CategoryName]()
				{
					const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(CategoryName);
					return State != nullptr && State->bShouldRender;
				},
				GetDisplayLabel, OnSetDisplayLabel,
				LOCTEXT("DisplayLabelCellTooltip", "Render the formatted text label for this category."));
		}

		// Unknown column: return an empty placeholder so the table layout stays well-formed if a new column is added to the header but not yet wired here.
		return SNullWidget::NullWidget;
	}

private:
	TSharedPtr<FLogCategoryFilterRow> Item;
	TArray<TSharedPtr<ELogVerbosity::Type>> VerbosityOptions;
	TFunction<void(FName, ELogVerbosity::Type)> OnSetRecordingVerbosity;
	TFunction<void(FName, bool)> OnSetShouldRecord;
	TFunction<void(FName, bool)> OnSetRecordingLabel;
	TFunction<bool(FName)> GetRecordingLabel;
	TFunction<void(FName, bool)> OnSetDisplayLabel;
	TFunction<bool(FName)> GetDisplayLabel;
	TFunction<bool()> CanChangeCategoryVerbosity;
	TFunction<bool()> RecordingVerbosityFilterActive;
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
		.OnSetShouldRecord([this](const FName InName, const bool bShouldRecord)
		{
			SetCategoryShouldRecord(InName, bShouldRecord);
		})
		.OnSetRecordingLabel([this](const FName InName, const bool bRecordLabel)
		{
			SetCategoryShouldRecordLabel(InName, bRecordLabel);
		})
		.GetRecordingLabel([this](const FName InName)
		{
			return GetCategoryShouldRecordLabel(InName);
		})
		.OnSetDisplayLabel([](const FName InName, const bool bRenderLabel)
		{
			AutoRTFM::UnreachableIfClosed();
			GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryShouldRenderLabel(InName, bRenderLabel);
		})
		.GetDisplayLabel([](const FName InName)
		{
			const FVisualLoggerCategoryDisplayState* State = GetDefault<UVisualLoggerUserSettings>()->FindCategoryDisplayState(InName);
			return State != nullptr && State->bRenderLabel;
		})
		.CanChangeCategoryVerbosity([this]()
		{
			return CanChangeCategoryVerbosity(NAME_None);
		})
		.RecordingVerbosityFilterActive([this]()
		{
			return bUsingVerbosityFilterWhenRecording;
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

	BeginPendingRefresh(*DebuggerData);

	// Snapshot-specific bookkeeping below: clear stale watchdog flags and stamp the request timestamp.
	// (BeginPendingRefresh handles bPendingRefresh + OnDataUpdated bind shared with the per-category command path.)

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

	// Send the snapshot request - the response carries PackedState for every registered category
	// plus the bUseVerbosityFilterWhenRecording toggle in a single round-trip.
	RemoteSessionsManager->SendCommand(SessionInfo->Address, FVisualLoggerFilterSnapshotMessage{});

	// Arm the timeout watchdog. Unregister any previously-armed one first so rapid Retry clicks do not stack
	// parallel tickers; the prior one would self-stop on its next tick when bSnapshotReceived flips, but
	// the brief overlap is wasteful.
	if (SnapshotTimeoutHandle.IsValid())
	{
		UnRegisterActiveTimer(SnapshotTimeoutHandle.ToSharedRef());
	}
	SnapshotTimeoutHandle = RegisterActiveTimer(SnapshotTimeoutTickInterval
		, FWidgetActiveTimerDelegate::CreateSP(this, &SLogCategoryFilter::TickSnapshotTimeout));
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

	// Recording column visibility tracks only the remote's reported capability, not the "Filter by verbosity" cap: when the cap is off
	// the columns stay visible and the verbosity combo hides while the column shrinks (parity with display), because the per-category record enable still applies.
	// On timeout (bRemoteRecordingSupported=false set by TickSnapshotTimeout) or render-only remotes, we hide the columns - there is no session to configure.
	const FVLogExtensionSessionData* CachedDebuggerData = GetVLogExtensionData();
	const bool bRemoteRecordingSupported = (CachedDebuggerData != nullptr) && CachedDebuggerData->bRemoteRecordingSupported;
	SetRecordingColumnVisibility(bRemoteRecordingSupported);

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

#if WITH_TRACE_BASED_DEBUGGERS
void SLogCategoryFilter::BeginPendingRefresh(FVLogExtensionSessionData& DebuggerData)
{
	// Mark session data as pending response so cells gate their interactivity until the remote echo lands.
	DebuggerData.bPendingRefresh = true;

	// Register the response callback. OnDataUpdated is a single-slot FSimpleDelegate: every command site (snapshot fetch, primary-toggle, per-category)
	// binds the SAME ApplyDebuggerDataToRows helper so a narrower lambda from a later site cannot silently swallow an in-flight snapshot response.
	// ApplyDebuggerDataToRows is idempotent across both response shapes (snapshot vs. per-category response).
	DebuggerData.OnDataUpdated.BindSPLambda(this, [this]()
	{
		ApplyDebuggerDataToRows();
	});
}
#endif // WITH_TRACE_BASED_DEBUGGERS

void SLogCategoryFilter::SetUseVerbosityLevelFiltering(const bool bEnable)
{
#if WITH_TRACE_BASED_DEBUGGERS
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return;
	}

	BeginPendingRefresh(*DebuggerData);

	// Hide the categories and display feedback for the waiting state
	if (Switcher)
	{
		Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForWaitingState);
	}

	// Send command to enable/disable the filtering
	RemoteSessionsManager->SendCommand(SessionInfo->Address, FVerbosityFilteringStateChangeCommandMessage{ .bEnableFiltering = bEnable });
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetRecordingColumnVisibility(const bool bVisible)
{
	// GetTotalWidth reads this to size the box; keep it in sync with the header columns below.
	bRecordingColumnsVisible = bVisible;

	if (HeaderRow)
	{
		// All three recording columns share visibility - they are meaningful only while the remote supports recording.
		HeaderRow->SetShowGeneratedColumn(ColumnIds::RecordingToggle, bVisible);
		HeaderRow->SetShowGeneratedColumn(ColumnIds::RecordingLabel, bVisible);
		HeaderRow->SetShowGeneratedColumn(ColumnIds::RecordingVerbosity, bVisible);
	}

	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

void SLogCategoryFilter::SetCategoryRecordingVerbosity(const FName InCategoryName, const ELogVerbosity::Type InVerbosity) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	// Verbosity-only; the ShouldRecord bit is owned by SetCategoryShouldRecord.
	AutoRTFM::UnreachableIfClosed();
	GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryRecordingVerbosity(InCategoryName, InVerbosity);

	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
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

	// Hide the categories and display feedback for the waiting state
	if (Switcher)
	{
		Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForWaitingState);
	}

	// No OnDataUpdated binding: the SyncVerbosityLevels callback bound on the last RefreshCategoryList stays
	// authoritative for whatever the server echoes back.
	// MirrorData=nullptr keeps the local mirror server-authoritative; FieldMask is verbosity-only so the
	// ShouldRecord bit (owned by SetCategoryShouldRecord) is not touched.
	constexpr uint16 FieldMask = static_cast<uint16>(VisualLogger::EFilterField::RecordingMaxVerbosity);
	Private::SendPerCategoryCommand(*RemoteSessionsManager, SessionInfo->Address, /*MirrorData=*/nullptr, InCategoryName, FieldMask,
		[InVerbosity](VisualLogger::FCategoryFilterPackedState& State)
		{
			State.SetRecordingMaxVerbosity(InVerbosity);
		});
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
	// Shared gate for per-row and header-bulk recording controls.
	// Requires: active session, initial snapshot received (matches the per-row Item->bSnapshotApplied gate), no command in flight.
	// On snapshot timeout bSnapshotReceived flips to true but the recording column is hidden via SetRecordingColumnVisibility, so the predicate's "true" answer is unreachable from the UI.
	if (const FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		if (!DebuggerData->bSnapshotReceived || DebuggerData->bPendingRefresh)
		{
			return false;
		}

		return true;
	}

	return false;
}

void SLogCategoryFilter::SendPerCategoryRecordingCommand(
	const FName CategoryName,
	const uint16 FieldMask,
	TFunctionRef<void(VisualLogger::FCategoryFilterPackedState&)> Mutate) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}
	// Optimistic local-mirror update so the header tri-state reflects the click immediately, rather than waiting for the message-bus round-trip.
	// The PerCategoryFilter response handler will overwrite this value on arrival, correcting if the remote disagreed.
	Private::SendPerCategoryCommand(*RemoteSessionsManager, SessionInfo->Address, GetVLogExtensionData(), CategoryName, FieldMask, Mutate);
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::ApplyBulkPerCategoryRecordingCommand(
	const uint16 FieldMask,
	TFunctionRef<void(VisualLogger::FCategoryFilterPackedState&)> Mutate) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}
	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		Private::SendPerCategoryCommand(*RemoteSessionsManager, SessionInfo->Address, DebuggerData, Item->CategoryName, FieldMask, Mutate);
	}
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetCategoryShouldRecord(const FName InCategoryName, const bool bShouldRecord) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	// Persist before the remote command so the toggle survives editor restart; mirrors SetCategoryRecordingVerbosity above.
	AutoRTFM::UnreachableIfClosed();
	GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryShouldRecord(InCategoryName, bShouldRecord);

	SendPerCategoryRecordingCommand(
		InCategoryName,
		static_cast<uint16>(VisualLogger::EFilterField::ShouldRecord),
		[bShouldRecord](VisualLogger::FCategoryFilterPackedState& State)
		{
			State.SetShouldRecord(bShouldRecord);
		});
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetCategoryShouldRecordLabel(const FName InCategoryName, const bool bRecordLabel) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	AutoRTFM::UnreachableIfClosed();
	GetMutableDefault<UVisualLoggerUserSettings>()->SetCategoryShouldRecordLabel(InCategoryName, bRecordLabel);

	SendPerCategoryRecordingCommand(
		InCategoryName,
		static_cast<uint16>(VisualLogger::EFilterField::RecordLabel),
		[bRecordLabel](VisualLogger::FCategoryFilterPackedState& State)
		{
			State.SetShouldRecordLabel(bRecordLabel);
		});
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
	// Verbosity-only: never changes the per-category record enable (ShouldRecord), and only touches categories that are
	// currently recording - a disabled category keeps its own verbosity for when it is re-enabled.
	// Enable/disable is the separate toggle-all action (SetAllFilteredShouldRecord).
	//
	// One per-category command is sent per recording row rather than a single FVisualLoggerBulkFilterCommandMessage:
	// the bulk message hits EVERY registered category on the remote, but this menu is scoped to the search-filtered subset visible in the widget.

	// Persist the verbosity for the recording rows first (single trailing SaveConfig).
	UVisualLoggerUserSettings* VisLogSettings = GetMutableDefault<UVisualLoggerUserSettings>();
	bool bAnyChanged = false;
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (Item && Item->IsRecording())
		{
			AutoRTFM::UnreachableIfClosed();
			VisLogSettings->SetCategoryRecordingVerbosity(Item->CategoryName, InVerbosity, /*bSaveConfig=*/false);
			bAnyChanged = true;
		}
	}
	if (bAnyChanged)
	{
		VisLogSettings->SaveConfig();
	}

#if WITH_TRACE_BASED_DEBUGGERS
	// Fan the verbosity (only) out to the remote for the same recording rows.
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}
	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	constexpr uint16 FieldMask = static_cast<uint16>(VisualLogger::EFilterField::RecordingMaxVerbosity);
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (Item && Item->IsRecording())
		{
			Private::SendPerCategoryCommand(*RemoteSessionsManager, SessionInfo->Address, DebuggerData, Item->CategoryName, FieldMask,
				[InVerbosity](VisualLogger::FCategoryFilterPackedState& State)
				{
					State.SetRecordingMaxVerbosity(InVerbosity);
				});
		}
	}
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetAllFilteredShouldRecord(const bool bShouldRecord)
{
	ApplyBulkRecordingSetting([bShouldRecord](UVisualLoggerUserSettings& Settings, const FName CategoryName)
		{
			AutoRTFM::UnreachableIfClosed();
			Settings.SetCategoryShouldRecord(CategoryName, bShouldRecord, /*bSaveConfig=*/false);
		});

	ApplyBulkPerCategoryRecordingCommand(
		static_cast<uint16>(VisualLogger::EFilterField::ShouldRecord),
		[bShouldRecord](VisualLogger::FCategoryFilterPackedState& State)
		{
			State.SetShouldRecord(bShouldRecord);
		});
}

void SLogCategoryFilter::SetAllFilteredShouldRecordLabel(const bool bShouldRecordLabel)
{
	// Enabled-only: a label rides its shape, so only touch categories that are currently recording (mirrors ApplyBulkRecordingVerbosity).
	UVisualLoggerUserSettings* VisLogSettings = GetMutableDefault<UVisualLoggerUserSettings>();
	bool bAnyChanged = false;
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (Item && Item->IsRecording())
		{
			AutoRTFM::UnreachableIfClosed();
			VisLogSettings->SetCategoryShouldRecordLabel(Item->CategoryName, bShouldRecordLabel, /*bSaveConfig=*/false);
			bAnyChanged = true;
		}
	}
	if (bAnyChanged)
	{
		VisLogSettings->SaveConfig();
	}

#if WITH_TRACE_BASED_DEBUGGERS
	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionsManager;
	TSharedPtr<TraceBasedDebuggers::FSessionInfo> SessionInfo;
	if (!GetActiveRemoteSession(RemoteSessionsManager, SessionInfo))
	{
		return;
	}
	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	const uint16 FieldMask = static_cast<uint16>(VisualLogger::EFilterField::RecordLabel);
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (Item && Item->IsRecording())
		{
			Private::SendPerCategoryCommand(*RemoteSessionsManager, SessionInfo->Address, DebuggerData, Item->CategoryName, FieldMask,
				[bShouldRecordLabel](VisualLogger::FCategoryFilterPackedState& State)
				{
					State.SetShouldRecordLabel(bShouldRecordLabel);
				});
		}
	}
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::ApplyBulkRecordingSetting(TFunctionRef<void(UVisualLoggerUserSettings&, FName)> ApplyOne) const
{
	// Recording-side parallel to ApplyBulkDisplaySetting. Pairs with ApplyBulkPerCategoryRecordingCommand: this writes the user-settings tier, that fans the change out to the remote.
	UVisualLoggerUserSettings* VisLogSettings = GetMutableDefault<UVisualLoggerUserSettings>();
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		ApplyOne(*VisLogSettings, Item->CategoryName);
	}
	VisLogSettings->SaveConfig();
}

void SLogCategoryFilter::ApplyBulkDisplaySetting(TFunctionRef<void(UVisualLoggerUserSettings&, FName)> ApplyOne)
{
	// Display side is local-authoritative: UVisualLoggerUserSettings setters write the struct field, mirror to the FVisualLogger runtime registry,
	// and (when bSaveConfig is true) persist to ini.
	// Callers pass bSaveConfig=false on each ApplyOne invocation; this helper does the single trailing SaveConfig so the loop produces one ini write rather than N.
	UVisualLoggerUserSettings* VisLogSettings = GetMutableDefault<UVisualLoggerUserSettings>();
	for (const TSharedPtr<FLogCategoryFilterRow>& Item : FilteredCategories)
	{
		if (!Item)
		{
			continue;
		}
		ApplyOne(*VisLogSettings, Item->CategoryName);
	}
	VisLogSettings->SaveConfig();

	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

void SLogCategoryFilter::ApplyBulkRenderingVerbosity(const ELogVerbosity::Type Verbosity)
{
	// Verbosity-only: never changes the per-category render enable (bShouldRender), and only touches categories that are
	// currently enabled - a disabled category keeps its own verbosity for when it is re-enabled.
	// Enable/disable is the separate toggle-all action (SetAllFilteredShouldRender); label rendering via SetAllFilteredShouldRenderLabel.
	ApplyBulkDisplaySetting([Verbosity](UVisualLoggerUserSettings& Settings, const FName CategoryName)
	{
		const FVisualLoggerCategoryDisplayState* State = Settings.FindCategoryDisplayState(CategoryName);
		if (State != nullptr && State->bShouldRender)
		{
			AutoRTFM::UnreachableIfClosed();
			Settings.SetCategoryRenderingVerbosity(CategoryName, Verbosity, /*bSaveConfig=*/false);
		}
	});
}

void SLogCategoryFilter::SetAllFilteredShouldRender(const bool bShouldRender)
{
	ApplyBulkDisplaySetting([bShouldRender](UVisualLoggerUserSettings& Settings, const FName CategoryName)
	{
		AutoRTFM::UnreachableIfClosed();
		Settings.SetCategoryShouldRender(CategoryName, bShouldRender, /*bSaveConfig=*/false);
	});
}

void SLogCategoryFilter::SetAllFilteredShouldRenderLabel(const bool bShouldRenderLabel)
{
	// Local-authoritative setter parallel to SetAllFilteredShouldRecordLabel (which uses the remote command bus).
	// Enabled-only: a label rides its shape, so only touch categories that are currently rendering.
	ApplyBulkDisplaySetting([bShouldRenderLabel](UVisualLoggerUserSettings& Settings, const FName CategoryName)
	{
		const FVisualLoggerCategoryDisplayState* State = Settings.FindCategoryDisplayState(CategoryName);
		if (State != nullptr && State->bShouldRender)
		{
			AutoRTFM::UnreachableIfClosed();
			Settings.SetCategoryShouldRenderLabel(CategoryName, bShouldRenderLabel, /*bSaveConfig=*/false);
		}
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredRemoteTriState(TFunctionRef<bool(const VisualLogger::FCategoryFilterPackedState&)> BitPredicate) const
{
	// Recording state lives on the remote and is mirrored into VisualLoggerCategoryFiltersByName on snapshot/response.
	// Categories absent from the mirror (or with no debugger data at all) count as Off.
	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	return TriState::Compute(FilteredCategories, [DebuggerData, &BitPredicate](const FName CategoryName)
	{
		if (DebuggerData == nullptr)
		{
			return false;
		}
		const uint32* PackedState = DebuggerData->VisualLoggerCategoryFiltersByName.Find(CategoryName);
		return PackedState != nullptr && BitPredicate(VisualLogger::FCategoryFilterPackedState(*PackedState));
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredDisplayTriStateImpl(TFunctionRef<bool(const FVisualLoggerCategoryDisplayState&)> StatePredicate) const
{
	const UVisualLoggerUserSettings* VisLogSettings = GetDefault<UVisualLoggerUserSettings>();
	return TriState::Compute(FilteredCategories, [VisLogSettings, &StatePredicate](const FName CategoryName)
	{
		const FVisualLoggerCategoryDisplayState* State = VisLogSettings->FindCategoryDisplayState(CategoryName);
		return State != nullptr && StatePredicate(*State);
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredRecordingTriState() const
{
	return ComputeFilteredRemoteTriState([](const VisualLogger::FCategoryFilterPackedState& State)
	{
		return State.ShouldRecord();
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredRecordLabelTriState() const
{
	return ComputeFilteredRemoteTriState([](const VisualLogger::FCategoryFilterPackedState& State)
	{
		return State.ShouldRecordLabel();
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredDisplayTriState() const
{
	return ComputeFilteredDisplayTriStateImpl([](const FVisualLoggerCategoryDisplayState& State)
	{
		return State.bShouldRender;
	});
}

ECategoryGroupState SLogCategoryFilter::ComputeFilteredDisplayLabelTriState() const
{
	return ComputeFilteredDisplayTriStateImpl([](const FVisualLoggerCategoryDisplayState& State)
	{
		return State.bRenderLabel;
	});
}

namespace ScalabilityMenu
{
	static const FName MenuName("RewindDebuggerVLog.ScalabilityMenu");

	// Lifecycle of the FUIAction-style submenu mirrors UE::UnrealEd::CreateToggleRealtimeEntry: ExecuteAction toggles, GetActionCheckState reads.
	FToolMenuEntry MakeCVarToggleEntry(FName EntryName, const TCHAR* CVarName, const FText& Label, const FText& Tooltip)
	{
		FToolUIAction Action;
		Action.ExecuteAction = FToolMenuExecuteAction::CreateLambda([CVarName](const FToolMenuContext&)
			{
				if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName))
				{
					CVar->SetWithCurrentPriority(CVar->GetInt() == 0 ? 1 : 0);
				}
			});
		Action.GetActionCheckState = FToolMenuGetActionCheckState::CreateLambda([CVarName](const FToolMenuContext&)
			{
				const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName);
				return (CVar && CVar->GetInt() != 0) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});
		return FToolMenuEntry::InitMenuEntry(EntryName, Label, Tooltip, FSlateIcon(), Action, EUserInterfaceActionType::ToggleButton);
	}

	template <typename TValue>
	TSharedRef<SWidget> MakeSpinBoxRow(
		const FText& Label,
		const FText& Tooltip,
		const TCHAR* CVarName,
		TValue SliderMin,
		TValue SliderMax,
		TValue DefaultValue)
	{
		constexpr float RowMinWidth = 220.f;
		constexpr float RowVPadding = 4.f;
		constexpr float RowHPadding = 8.f;
		return SNew(SBox)
		.Padding(FMargin(RowHPadding, RowVPadding))
		.MinDesiredWidth(RowMinWidth)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, RowHPadding, 0.f))
			[
				SNew(STextBlock).Text(Label)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(SSpinBox<TValue>)
				.MinValue(SliderMin)
				.MaxValue(SliderMax)
				.MinSliderValue(SliderMin)
				.MaxSliderValue(SliderMax)
				.ToolTipText(Tooltip)
				.Value_Lambda([CVarName, DefaultValue]() -> TValue
					{
						const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName);
						if constexpr (std::is_same_v<TValue, float>)
						{
							return CVar ? CVar->GetFloat() : DefaultValue;
						}
						else
						{
							return CVar ? CVar->GetInt() : DefaultValue;
						}
					})
				.OnValueChanged_Lambda([CVarName](const TValue NewValue)
					{
						if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName))
						{
							CVar->SetWithCurrentPriority(NewValue);
						}
					})
			]
		];
	}

	void RegisterIfNeeded()
	{
		UToolMenus* ToolMenus = UToolMenus::Get();
		if (ToolMenus == nullptr || ToolMenus->IsMenuRegistered(MenuName))
		{
			return;
		}

		UToolMenu* Menu = ToolMenus->RegisterMenu(MenuName, NAME_None, EMultiBoxType::Menu, /*bWarnIfAlreadyRegistered*/ false);
		Menu->bShouldCloseWindowAfterMenuSelection = false;

		FToolMenuSection& ScalabilitySection = Menu->FindOrAddSection(TEXT("Scalability"), LOCTEXT("ScalabilityMenuSection", "Visual log debug shape"));
		ScalabilitySection.AddEntry(MakeCVarToggleEntry(
			TEXT("TransparencyEnabled"),
			DebugDraw::CVarNames::TransparencyEnabled,
			LOCTEXT("TransparencyEnabled", "Transparency Enabled"),
			LOCTEXT("TransparencyEnabledTooltip", "When on (default), shapes honor their submitted alpha and use the translucent render passes.\n"
				"Disable to clamp every submitted alpha to 255 - skips the translucent sort + draw at the cost of fully-opaque shapes.\n"
				"Mirrors UE.DebugDraw.TransparencyEnabled CVar.")));
		ScalabilitySection.AddEntry(MakeCVarToggleEntry(
			TEXT("WorldDepthEnabled"),
			DebugDraw::CVarNames::WorldDepthEnabled,
			LOCTEXT("WorldDepth", "World Depth Enabled"),
			LOCTEXT("WorldDepthTooltip", "Honor world depth for occluded shapes.\n"
				"Disable to skip the scene-depth-copy pass and render every shape on top.\n"
				"Mirrors UE.DebugDraw.WorldDepthEnabled.")));
		ScalabilitySection.AddEntry(MakeCVarToggleEntry(
			TEXT("SolidOutline"),
			DebugDraw::CVarNames::SolidOutline,
			LOCTEXT("SolidOutline", "Solid Outline"),
			LOCTEXT("SolidOutlineTooltip", "Draw the wireframe outline on top of Solid* shapes.\n"
				"Disable to save line entries in solid-heavy scenes.\n"
				"Mirrors UE.DebugDraw.SolidOutline.")));

		// Slider range mirrors the runtime soft bounds (DebugDrawModule.cpp::ScaleSegments); the CVar accepts any float so console users can go outside this range.
		constexpr float SegmentMultiplierSliderMin = 0.25f;
		constexpr float SegmentMultiplierSliderMax = 2.0f;
		ScalabilitySection.AddEntry(FToolMenuEntry::InitWidget(
			TEXT("SegmentMultiplier"),
			MakeSpinBoxRow<float>(
				LOCTEXT("SegmentMultiplier", "Segment Multiplier"),
				LOCTEXT("SegmentMultiplierTooltip", "Multiplier applied to the segment count of every curved debug shape.\n"
					"Mirrors UE.DebugDraw.SegmentMultiplier."),
				DebugDraw::CVarNames::SegmentMultiplier,
				SegmentMultiplierSliderMin,
				SegmentMultiplierSliderMax,
				1.0f),
			FText::GetEmpty(),
			/*bNoIndent*/ true));

		ScalabilitySection.AddEntry(FToolMenuEntry::InitWidget(
			TEXT("SphereMaxSides"),
			MakeSpinBoxRow<int32>(
				LOCTEXT("SphereMaxSides", "Sphere Max Sides"),
				LOCTEXT("SphereMaxSidesTooltip", "Hard cap on Sphere wireframe segment count (UV grid; cost is quadratic in N).\n"
					"Applied AFTER Segment Multiplier.\n"
					"Mirrors UE.DebugDraw.SphereMaxSides."),
				DebugDraw::CVarNames::SphereMaxSides,
				UE::DebugDraw::SphereMaxSidesUserFloor,
				UE::DebugDraw::SphereMaxSidesUserCeiling,
				12),
			FText::GetEmpty(),
			/*bNoIndent*/ true));
	}
} // namespace ScalabilityMenu

namespace SettingsMenu
{
	static const FName MenuName("RewindDebuggerVLog.SettingsMenu");

	void RegisterIfNeeded()
	{
		UToolMenus* ToolMenus = UToolMenus::Get();
		if (ToolMenus == nullptr || ToolMenus->IsMenuRegistered(MenuName))
		{
			return;
		}

		UToolMenu* Menu = ToolMenus->RegisterMenu(MenuName, NAME_None, EMultiBoxType::Menu, /*bWarnIfAlreadyRegistered*/ false);
		Menu->bShouldCloseWindowAfterMenuSelection = true;

		// Single-section menu: pass FText() so no visible header renders (mirrors LevelEditorSubmenus::CreateGestureDirectionWidget at LevelEditorSubmenus.cpp:845).
		// The FName stays so menu-extension hooks can target the section.
		FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("RelatedSettings"), FText());

		// Stateless lambdas convert to function pointers, so each settings link captures only the GetDefault accessor with no allocation.
		auto AddSettingsLink = [&Section](FName EntryName, const FText& Label, const FText& Tooltip, const UDeveloperSettings* (*GetSettings)())
			{
				FToolUIAction Action;
				Action.ExecuteAction = FToolMenuExecuteAction::CreateLambda([GetSettings](const FToolMenuContext&)
					{
						if (const UDeveloperSettings* Settings = GetSettings())
						{
							ISettingsModule& SettingsModule = FModuleManager::LoadModuleChecked<ISettingsModule>("Settings");
							SettingsModule.ShowViewer(Settings->GetContainerName(), Settings->GetCategoryName(), Settings->GetSectionName());
						}
					});
				Section.AddMenuEntry(EntryName, Label, Tooltip, FSlateIcon(), Action);
			};

		AddSettingsLink(
			TEXT("OpenRewindDebuggerVLogSettings"),
			LOCTEXT("OpenRewindDebuggerVLogSettings", "Rewind Debugger - Visual Logging (User)..."),
			LOCTEXT("OpenRewindDebuggerVLogSettingsTooltip", "Open the Rewind Debugger Visual Log settings panel (selected-objects scoping, HUD log lines)."),
			[]() -> const UDeveloperSettings* { return GetDefault<URewindDebuggerVLogSettings>(); });

		AddSettingsLink(
			TEXT("OpenVisualLoggerUserSettings"),
			LOCTEXT("OpenVisualLoggerUserSettings", "VisualLogger (User)..."),
			LOCTEXT("OpenVisualLoggerUserSettingsTooltip", "Open the per-user VisualLogger settings panel (display filters, per-category recording overrides)."),
			[]() -> const UDeveloperSettings* { return GetDefault<UVisualLoggerUserSettings>(); });

		AddSettingsLink(
			TEXT("OpenVisualLoggerSettings"),
			LOCTEXT("OpenVisualLoggerSettings", "VisualLogger (Project)..."),
			LOCTEXT("OpenVisualLoggerSettingsTooltip", "Open the project-wide VisualLogger settings panel (recording defaults, verbosity-filter policy)."),
			[]() -> const UDeveloperSettings* { return GetDefault<UVisualLoggerSettings>(); });
	}
} // namespace SettingsMenu

TSharedRef<SWidget> SLogCategoryFilter::BuildScalabilityMenu()
{
	// Throttling: the parent filter widget (wrapped in SMenuThrottleGuard at RewindDebuggerVLog.cpp) remains alive while this nested popup is open, so the editor keeps redrawing.
	ScalabilityMenu::RegisterIfNeeded();
	return UToolMenus::Get()->GenerateWidget(ScalabilityMenu::MenuName, FToolMenuContext());
}

TSharedRef<SWidget> SLogCategoryFilter::BuildSettingsMenu()
{
	SettingsMenu::RegisterIfNeeded();
	return UToolMenus::Get()->GenerateWidget(SettingsMenu::MenuName, FToolMenuContext());
}

} // UE::RewindDebugger
#undef LOCTEXT_NAMESPACE
