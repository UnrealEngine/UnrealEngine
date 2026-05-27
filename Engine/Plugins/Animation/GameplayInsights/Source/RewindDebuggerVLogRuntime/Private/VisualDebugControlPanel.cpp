// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualDebugControlPanel.h"

#if UE_VISUAL_DEBUG_CONTROL_PANEL_ENABLED

#include "Containers/UnrealString.h"
#include "Debug/DebugDrawShapeSink.h"
#include "DebugDrawCVarNames.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "Layout/Margin.h"
#include "Logging/LogVerbosity.h"
#include "Math/Vector2D.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "SlateIM.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Templates/UniquePtr.h"
#include "Types/SlateEnums.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerCategoryFilter.h"
#if UE_DEBUG_RECORDING_ENABLED
#include "VisualLogger/VisualLoggerSettings.h"
#endif
#if UE_DEBUG_RENDERING_ENABLED
// UVisualLoggerUserSettings owns the per-user persisted display-side state consumed by the rendering-verbosity toggle below.
#include "VisualLogger/VisualLoggerUserSettings.h"
#endif
#if WITH_EDITOR
// ISettingsModule deep-links to the project-settings page for VLog; the deep link is editor-only because ISettingsModule lives in the editor settings stack.
#include "ISettingsModule.h"
#include "Modules/ModuleManager.h"
#endif

namespace UE::VisualLogger::Private::ControlPanel
{

const FVector2f WindowSize(1280.0f, 820.0f);

const TArray<FString>& GetVerbosityOptions()
{
	// Index == ELogVerbosity::Type so combos roundtrip with a direct cast.
	static const TArray<FString> Options = []()
	{
		TArray<FString> Result;
		Result.Reserve(ELogVerbosity::NumVerbosity);
		for (int32 Verb = ELogVerbosity::NoLogging; Verb < ELogVerbosity::NumVerbosity; ++Verb)
		{
			Result.Emplace(::ToString(static_cast<ELogVerbosity::Type>(Verb)));
		}
		return Result;
	}();
	return Options;
}

ELogVerbosity::Type OptionIndexToVerbosity(const int32 Index)
{
	const int32 Clamped = FMath::Clamp(Index, 0, static_cast<int32>(ELogVerbosity::NumVerbosity) - 1);
	return static_cast<ELogVerbosity::Type>(Clamped);
}

// CVar row helpers: per-frame read + draw + write-back via Set(ECVF_SetByConsole) so FConsoleVariableDelegate fires.
// Shows "(unavailable)" when the lookup returns null (DebugDraw module not loaded yet).
//
// FindConsoleVariable is called per row per frame; bTrackFrequentCalls=false bypasses IConsoleManager's "many FindConsoleObject() calls" warning.

constexpr float CVarLabelColumnWidth = 220.f;
constexpr float CVarValueColumnWidth = 200.f;

void DrawCVarBoolRow(const TCHAR* CVarName, const TCHAR* Label)
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Padding(FMargin(0.f, 2.f));
	SlateIM::BeginHorizontalStack();
	{
		SlateIM::AutoSize();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::MinWidth(CVarLabelColumnWidth);
		SlateIM::Text(Label);

		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName, /*bTrackFrequentCalls=*/false);
		if (CVar != nullptr)
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::SetToolTip(CVar->GetHelp());
			bool Value = CVar->GetBool();
			if (SlateIM::CheckBox(Value))
			{
				CVar->Set(Value, ECVF_SetByConsole);
			}
		}
		else
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Text(TEXT("(unavailable)"));
		}

		SlateIM::AutoSize();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Padding(FMargin(8.f, 0.f, 0.f, 0.f));
		SlateIM::Text(CVarName);
	}
	SlateIM::EndHorizontalStack();
}

void DrawCVarIntRow(const TCHAR* CVarName, const TCHAR* Label, const TOptional<int32> Min = {}, const TOptional<int32> Max = {})
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Padding(FMargin(0.f, 2.f));
	SlateIM::BeginHorizontalStack();
	{
		SlateIM::AutoSize();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::MinWidth(CVarLabelColumnWidth);
		SlateIM::Text(Label);

		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName, /*bTrackFrequentCalls=*/false);
		if (CVar != nullptr)
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(CVarValueColumnWidth);
			SlateIM::SetToolTip(CVar->GetHelp());
			int32 Value = CVar->GetInt();
			if (SlateIM::SpinBox(Value, Min, Max))
			{
				CVar->Set(Value, ECVF_SetByConsole);
			}
		}
		else
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Text(TEXT("(unavailable)"));
		}

		SlateIM::AutoSize();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Padding(FMargin(8.f, 0.f, 0.f, 0.f));
		SlateIM::Text(CVarName);
	}
	SlateIM::EndHorizontalStack();
}

void DrawCVarFloatRow(const TCHAR* CVarName, const TCHAR* Label, const TOptional<float> Min = {}, const TOptional<float> Max = {})
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Padding(FMargin(0.f, 2.f));
	SlateIM::BeginHorizontalStack();
	{
		SlateIM::AutoSize();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::MinWidth(CVarLabelColumnWidth);
		SlateIM::Text(Label);

		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName, /*bTrackFrequentCalls=*/false);
		if (CVar != nullptr)
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(CVarValueColumnWidth);
			SlateIM::SetToolTip(CVar->GetHelp());
			float Value = CVar->GetFloat();
			if (SlateIM::SpinBox(Value, Min, Max))
			{
				CVar->Set(Value, ECVF_SetByConsole);
			}
		}
		else
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Text(TEXT("(unavailable)"));
		}

		SlateIM::AutoSize();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Padding(FMargin(8.f, 0.f, 0.f, 0.f));
		SlateIM::Text(CVarName);
	}
	SlateIM::EndHorizontalStack();
}

// "NormalFontBold" is in StarshipCoreStyle (runtime); "BoldFont" is editor-only and degrades silently in cooked builds.
const FTextBlockStyle& GetSectionHeaderStyle()
{
	static const FTextBlockStyle Style = []()
	{
		FTextBlockStyle Out;
		FSlateFontInfo BoldFont = FAppStyle::GetFontStyle("NormalFontBold");
		BoldFont.Size = 13;
		Out.SetFont(BoldFont);
		Out.SetColorAndOpacity(FLinearColor(0.95f, 0.85f, 0.55f, 1.0f));
		return Out;
	}();
	return Style;
}

void DrawSectionHeader(const TCHAR* Title)
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Padding(FMargin(0.f, 12.f, 0.f, 4.f));
	// 3-arg overload required: the 2-arg form forces FSlateColor::UseForeground(), which STextBlock::SetColorAndOpacity then writes over the style's ColorAndOpacity (see SlateIM_Widgets.cpp).
	const FTextBlockStyle& Style = GetSectionHeaderStyle();
	SlateIM::Text(Title, Style.ColorAndOpacity, &Style);
}

// Lighter / smaller header for nested categories under a section.
// Demoted vs DrawSectionHeader so two-level hierarchies (e.g. DebugDraw tab: plugin -> Capacity / Render quality / Shader-text) read at a glance.
const FTextBlockStyle& GetSubsectionHeaderStyle()
{
	static const FTextBlockStyle Style = []()
	{
		FTextBlockStyle Out;
		FSlateFontInfo BoldFont = FAppStyle::GetFontStyle("NormalFontBold");
		BoldFont.Size = 11;
		Out.SetFont(BoldFont);
		Out.SetColorAndOpacity(FLinearColor(0.75f, 0.75f, 0.75f, 1.0f));
		return Out;
	}();
	return Style;
}

void DrawSubsectionHeader(const TCHAR* Title)
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Padding(FMargin(12.f, 8.f, 0.f, 2.f));
	// See DrawSectionHeader for why the color is passed explicitly via the 3-arg overload.
	const FTextBlockStyle& Style = GetSubsectionHeaderStyle();
	SlateIM::Text(Title, Style.ColorAndOpacity, &Style);
}

// 1-px-tall horizontal divider used to break the Categories tab into bands; HAlign_Fill stretches horizontally, DesiredSize.Y pins height.
void DrawSectionSeparator()
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Padding(FMargin(0.f, 8.f));
	SlateIM::Image(FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.12f)), FVector2D(1.f, 1.f));
}

// Module-scope ownership; panel is constructed at EndOfEngineInit (after Slate is up) and torn down at OnPreExit.
TUniquePtr<FVisualDebugControlPanel> GControlPanel;

// Lambda + destructor touch the AUTORTFM_DISABLE class; BEGIN/END forwards the attribute to this namespace-scope code.
AUTORTFM_DISABLE_BEGIN
void DestroyControlPanel()
{
	GControlPanel.Reset();
}

FDelayedAutoRegisterHelper GControlPanelAutoRegister(
	EDelayedRegisterRunPhase::EndOfEngineInit,
	[]()
	{
		// Guards Live-Coding re-fire AND doubles as OnPreExit-subscription guard (panel lives for the process).
		// Edge case unprotected: a manual Destroy then a re-fire would add a duplicate OnPreExit entry; harmless (both Resets are no-ops on null), no current path triggers it.
		if (!GControlPanel)
		{
			GControlPanel = MakeUnique<FVisualDebugControlPanel>();
			FCoreDelegates::OnPreExit.AddStatic(&DestroyControlPanel);
		}
	});
AUTORTFM_DISABLE_END

} // namespace UE::VisualLogger::Private::ControlPanel

FVisualDebugControlPanel::FVisualDebugControlPanel()
	: FSlateIMWindowBase(
		TEXT("Visual Debug Control Panel"),
		UE::VisualLogger::Private::ControlPanel::WindowSize,
		TEXT("vislog.ToggleControlPanel"),
		TEXT("Toggle a SlateIM control panel that surfaces every per-category VLog filter and every UE::DebugDraw runtime CVar in a single tabbed UI."))
{
}

void FVisualDebugControlPanel::EnableWidget()
{
	// Re-snapshot when the window is opened: console commands or the message bus may
	// have mutated the filter rows while the window was hidden.
	bNeedsSnapshotRefresh = true;
	FSlateIMWindowBase::EnableWidget();
}

void FVisualDebugControlPanel::RefreshSnapshot()
{
	using namespace UE::VisualLogger::Private::ControlPanel;

	TArray<TPair<FName, uint32>> Snapshot;
	FVisualLogger::SnapshotCategoryFilters(Snapshot);

	Entries.Reset();
	Entries.Reserve(Snapshot.Num());
	for (const TPair<FName, uint32>& Row : Snapshot)
	{
		const UE::VisualLogger::FCategoryFilterPackedState State(Row.Value);
		FFilterEntry Entry;
		Entry.CategoryName = Row.Key;
		Entry.DisplayName = Row.Key.ToString();
		Entry.bShouldRecord = State.ShouldRecord();
		Entry.bShouldRender = State.ShouldRender();
		Entry.bRecordLabel = State.ShouldRecordLabel();
		Entry.bRenderLabel = State.ShouldRenderLabel();
		Entry.RecordingVerbosityIndex = static_cast<int32>(State.GetRecordingMaxVerbosity());
		Entry.RenderingVerbosityIndex = static_cast<int32>(State.GetRenderingMaxVerbosity());
		Entries.Emplace(MoveTemp(Entry));
	}

	Entries.Sort([](const FFilterEntry& A, const FFilterEntry& B)
	{
		return A.DisplayName < B.DisplayName;
	});

	bNeedsSnapshotRefresh = false;
	RefreshFilteredView();
}

void FVisualDebugControlPanel::RefreshFilteredView()
{
	FilteredIndices.Reset();
	FilteredIndices.Reserve(Entries.Num());

	const bool bHasFilter = !NameFilter.InputText.IsEmpty() && NameFilter.TextFilter.IsValid();
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		if (!bHasFilter || NameFilter.TextFilter->PassesFilter(Entries[Index].DisplayName))
		{
			FilteredIndices.Add(Index);
		}
	}
}

void FVisualDebugControlPanel::ApplyBulkRecordingVerbosity(const int32 VerbosityIndex)
{
	using namespace UE::VisualLogger::Private::ControlPanel;

	const ELogVerbosity::Type Verbosity = OptionIndexToVerbosity(VerbosityIndex);
	for (const int32 EntryIndex : FilteredIndices)
	{
		if (Entries.IsValidIndex(EntryIndex))
		{
			FFilterEntry& Entry = Entries[EntryIndex];
			FVisualLogger::SetCategoryRecordingVerbosity(Entry.CategoryName, Verbosity);
			Entry.RecordingVerbosityIndex = VerbosityIndex;
		}
	}
}

void FVisualDebugControlPanel::ApplyBulkRenderingVerbosity(const int32 VerbosityIndex)
{
	using namespace UE::VisualLogger::Private::ControlPanel;

	const ELogVerbosity::Type Verbosity = OptionIndexToVerbosity(VerbosityIndex);
	for (const int32 EntryIndex : FilteredIndices)
	{
		if (Entries.IsValidIndex(EntryIndex))
		{
			FFilterEntry& Entry = Entries[EntryIndex];
			FVisualLogger::SetCategoryRenderingVerbosity(Entry.CategoryName, Verbosity);
			Entry.RenderingVerbosityIndex = VerbosityIndex;
		}
	}
}

void FVisualDebugControlPanel::SetAllFilteredShouldRecord(const bool bShouldRecord)
{
	for (const int32 EntryIndex : FilteredIndices)
	{
		if (Entries.IsValidIndex(EntryIndex))
		{
			FFilterEntry& Entry = Entries[EntryIndex];
			FVisualLogger::SetCategoryShouldRecord(Entry.CategoryName, bShouldRecord);
			Entry.bShouldRecord = bShouldRecord;
		}
	}
}

void FVisualDebugControlPanel::SetAllFilteredShouldRender(const bool bShouldRender)
{
	for (const int32 EntryIndex : FilteredIndices)
	{
		if (Entries.IsValidIndex(EntryIndex))
		{
			FFilterEntry& Entry = Entries[EntryIndex];
			FVisualLogger::SetCategoryShouldRender(Entry.CategoryName, bShouldRender);
			Entry.bShouldRender = bShouldRender;
		}
	}
}

void FVisualDebugControlPanel::SetAllFilteredRecordLabel(const bool bRecordLabel)
{
	for (const int32 EntryIndex : FilteredIndices)
	{
		if (Entries.IsValidIndex(EntryIndex))
		{
			FFilterEntry& Entry = Entries[EntryIndex];
			FVisualLogger::SetCategoryRecordLabel(Entry.CategoryName, bRecordLabel);
			Entry.bRecordLabel = bRecordLabel;
		}
	}
}

void FVisualDebugControlPanel::SetAllFilteredRenderLabel(const bool bRenderLabel)
{
	for (const int32 EntryIndex : FilteredIndices)
	{
		if (Entries.IsValidIndex(EntryIndex))
		{
			FFilterEntry& Entry = Entries[EntryIndex];
			FVisualLogger::SetCategoryRenderLabel(Entry.CategoryName, bRenderLabel);
			Entry.bRenderLabel = bRenderLabel;
		}
	}
}

void FVisualDebugControlPanel::DrawWindow(const float DeltaTime)
{
	// SlateIM tab hierarchy: TabGroup contains TabStacks (or TabSplitters); a TabStack contains the actual Tabs.
	// Tabs called directly inside TabGroup crash inside SImTabGroup::UpdateChild because the working stack is empty.
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::Fill();
	SlateIM::Padding(FMargin(6.0f));
	SlateIM::BeginTabGroup(TEXT("VisualDebugControlPanel"));
	{
		SlateIM::BeginTabStack();
		{
			// EndTab must always be called, even when BeginTab returns false (the return value only signals whether the tab is foregrounded; the container push happens regardless).
			if (SlateIM::BeginTab(TEXT("Categories"), {.TabTitle = NSLOCTEXT("VisualDebugControlPanel", "VisualLoggerSpecificTab", "Visual Logger")}))
			{
				DrawVLogSpecificTab(DeltaTime);
			}
			SlateIM::EndTab();

			if (SlateIM::BeginTab(TEXT("DebugDraw"), {.TabTitle = NSLOCTEXT("VisualDebugControlPanel", "DebugDrawTab", "DebugDraw")}))
			{
				DrawDebugDrawTab();
			}
			SlateIM::EndTab();
		}
		SlateIM::EndTabStack();
	}
	SlateIM::EndTabGroup();
}

void FVisualDebugControlPanel::DrawVLogSpecificTab(const float DeltaTime)
{
	using namespace UE::VisualLogger::Private::ControlPanel;

	// VLog-only knobs only (pure DrawDebug knobs live in the DebugDraw tab).
	// Two rendering-pipeline toggles grouped here: live immediate render (UE_VLOG_* path) + replay shader pipeline (SVisualLogger UI scrub path).
	{
		DrawSectionHeader(TEXT("Rendering pipeline"));

#if UE_DEBUG_RENDERING_ENABLED
		// Live UE_VLOG_* shapes render during emit when this is on.
		// CVar lookup with FVisualLogger::SetImmediateRenderEnabled fallback for the no-CVar-registered startup window (atomic-only safety net).
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Padding(FMargin(0.f, 2.f));
		SlateIM::BeginHorizontalStack();
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(CVarLabelColumnWidth);
			SlateIM::Text(TEXT("Immediate render"));

			bool bImmediateRender = FVisualLogger::IsImmediateRenderEnabled();
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			if (SlateIM::CheckBox(bImmediateRender))
			{
				if (IConsoleVariable* ImmediateRenderCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("vislog.ImmediateRender")))
				{
					ImmediateRenderCVar->Set(bImmediateRender, ECVF_SetByConsole);
				}
				else
				{
					FVisualLogger::SetImmediateRenderEnabled(bImmediateRender);
				}
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(8.f, 0.f, 0.f, 0.f));
			SlateIM::Text(TEXT("vislog.ImmediateRender"));
		}
		SlateIM::EndHorizontalStack();
#endif

		// Replay shader pipeline: SVisualLogger UI scrub routes through UE::DebugDraw::* (post-PP) instead of FDebugRenderSceneProxy aggregation.
		// Disable the row when no IDebugDrawShapeSink is registered so the dependency is visible (the runtime guard in ShaderPipeline::IsEnabled also auto-falls back).
		const bool bShapeSinkAvailable = IModularFeatures::Get().IsModularFeatureAvailable(IDebugDrawShapeSink::GetModularFeatureName());
		if (!bShapeSinkAvailable)
		{
			SlateIM::BeginDisabledState();
		}

		DrawCVarBoolRow(TEXT("vislog.UseShaderPipeline"), TEXT("Use shader pipeline (replay)"));
		if (!bShapeSinkAvailable)
		{
			SlateIM::EndDisabledState();

			// Inline note so the disabled state is self-explanatory; the user otherwise sees a grayed-out toggle with no context.
			SlateIM::HAlign(HAlign_Fill);
			SlateIM::Padding(FMargin(CVarLabelColumnWidth, 0.f, 0.f, 2.f));
			SlateIM::Text(TEXT("(no IDebugDrawShapeSink registered - DebugDraw plugin unavailable)"));
		}
	}

	DrawSectionSeparator();

	DrawSectionHeader(TEXT("Category Filtering"));

	// Periodic snapshot tracks external mutations (vislog.filter.* commands, message-bus updates, RewindDebugger UI).
	// Read-locked walk over a TChunkedArray; 1 Hz cost is negligible.
	constexpr float AutoRefreshIntervalSeconds = 1.0f;
	if (bAutoRefresh)
	{
		TimeSinceLastRefresh += DeltaTime;
		if (TimeSinceLastRefresh >= AutoRefreshIntervalSeconds)
		{
			bNeedsSnapshotRefresh = true;
			TimeSinceLastRefresh = 0.0f;
		}
	}
	else
	{
		// Zero on off so re-enabling restarts from 0 rather than mid-interval; resume-from-saved leaks state and surprises users who toggle quickly.
		TimeSinceLastRefresh = 0.0f;
	}

	if (bNeedsSnapshotRefresh)
	{
		RefreshSnapshot();
	}

	const TArray<FString>& VerbosityOptions = GetVerbosityOptions();

	if (!bBulkSelectionInitialized && VerbosityOptions.IsValidIndex(ELogVerbosity::Display))
	{
		// Seed bulk dropdowns to "Display" on first draw; constructor is too early (SlateIM option list not built yet).
		BulkRecordingVerbosityIndex = static_cast<int32>(ELogVerbosity::Display);
		BulkRenderingVerbosityIndex = static_cast<int32>(ELogVerbosity::Display);
		bBulkSelectionInitialized = true;
	}

	constexpr float NameColumnWidth = 240.0f;
	constexpr float OnOffColumnWidth = 40.0f;
	constexpr float VerbosityColumnWidth = 150.0f;
	constexpr float LabelColumnWidth = 40.0f;
	constexpr float ArmLabelColumnWidth = 80.0f;
	const FVector2D HeaderIconSize(16.0, 16.0);
	// Header (SImage 16 px) and row (Starship Checkbox: 18 px BackgroundImage + 2 px FCheckBoxStyle::Padding = 20 px) have different intrinsic widths.
	// Different paddings let both land on the same 40 px slot.
	// MinWidth/MaxWidth alternatives stretch SImage: SlateIM wraps cells in SBox(HAlign_Fill) (SImStackBox.cpp:70-92).
	static constexpr float HeaderIconContentWidth = 16.0f;
	static constexpr float RowCheckBoxContentWidth = 20.0f;
	const FMargin HeaderOnOffCellPadding((OnOffColumnWidth - HeaderIconContentWidth) * 0.5f, 0.0f);
	const FMargin HeaderLabelCellPadding((LabelColumnWidth - HeaderIconContentWidth) * 0.5f, 0.0f);
	const FMargin RowOnOffCellPadding((OnOffColumnWidth - RowCheckBoxContentWidth) * 0.5f, 0.0f);
	const FMargin RowLabelCellPadding((LabelColumnWidth - RowCheckBoxContentWidth) * 0.5f, 0.0f);

	// Read primary toggles once; they drive per-row + bulk-verbosity gray-out so the UI matches ResolveAndCheckFilter's runtime gating.
#if UE_DEBUG_RECORDING_ENABLED
	const bool bRecordingVerbosityActive = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
#else
	constexpr bool bRecordingVerbosityActive = false;
#endif
#if UE_DEBUG_RENDERING_ENABLED
	const bool bRenderingVerbosityActive = FVisualLogger::IsUsingVerbosityFilterWhenRendering();
#else
	constexpr bool bRenderingVerbosityActive = false;
#endif

	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::Fill();
	SlateIM::BeginVerticalStack();
	{
		// Search row.
		// HAlign_Left + fixed SearchFieldWidth keep the trailing buttons clustered next to the search field rather than shoved to the window's right edge.
		SlateIM::HAlign(HAlign_Left);
		SlateIM::BeginHorizontalStack();
		{
			constexpr float SearchFieldWidth = 280.f;
			SlateIM::AutoSize();
			SlateIM::HAlign(HAlign_Fill);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(SearchFieldWidth);
			SlateIM::MaxWidth(SearchFieldWidth);
			if (SlateIM::TextFilter(NameFilter, TEXT("Search categories...")))
			{
				RefreshFilteredView();
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Refresh")))
			{
				bNeedsSnapshotRefresh = true;
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			SlateIM::CheckBox(bAutoRefresh, {.Label = TEXT("Auto-refresh (1s)")});

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Reset all to default")))
			{
				FVisualLogger::ResetAllCategoryFiltersToDefault();
				bNeedsSnapshotRefresh = true;
			}

#if WITH_EDITOR
			// Editor-only deep-links to the project / per-user VLog settings pages.
			// ISettingsModule is editor-only; the rest of the panel runs in cooked builds too, so this branch must compile out when WITH_EDITOR is 0.
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
			SlateIM::SetToolTip(TEXT("Open the VisualLogger page in Project Settings (recording-side policy: UVisualLoggerSettings)."));
			if (SlateIM::Button(TEXT("Project settings")))
			{
				if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
				{
					// Section name is the C++ class name (UDeveloperSettings::GetSectionName() default).
					// "VisualLogger" (without the Settings suffix) lands on the page header but does not scroll-to / select the section.
					SettingsModule->ShowViewer("Project", "Engine", "VisualLoggerSettings");
				}
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			SlateIM::SetToolTip(TEXT("Open the per-user VisualLogger (User) page in Editor Preferences (display-side state: UVisualLoggerUserSettings)."));
			if (SlateIM::Button(TEXT("User settings")))
			{
				if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
				{
					SettingsModule->ShowViewer("Editor", "General", "VisualLoggerUserSettings");
				}
			}
#endif // WITH_EDITOR
		}
		SlateIM::EndHorizontalStack();

		// Section break: controls band above (search / primary toggles / bulk apply) -> count band below.
		DrawSectionSeparator();

		// Summary line: filtered / total category counts.
		// Total counts categories registered with the registry; first-touch is when a UE_VLOG macro fires.
		// When the search is empty FilteredIndices == Entries, so we collapse to "N categories" and only spell out both counts when the user is narrowing.
		const bool bSearchActive = !NameFilter.InputText.IsEmpty();
		const FString Summary = bSearchActive
			? FString::Printf(TEXT("%d / %d categories"), FilteredIndices.Num(), Entries.Num())
			: FString::Printf(TEXT("%d categories"), Entries.Num());
		SlateIM::AutoSize();
		SlateIM::Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
		SlateIM::Text(Summary);

		// Section break: count band above -> list band below (column header + scrollable rows).
		DrawSectionSeparator();

		// Verbosity-filter toggles (recording + rendering). Immediate-render moved to the Rendering pipeline section above.
		// Each toggle maps to FVisualLogger::bUseVerbosityFilter* atomic; when off the arm bypasses the per-category MaxVerbosity cap.
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		SlateIM::BeginHorizontalStack();
		{
#if UE_DEBUG_RECORDING_ENABLED
			bool bUseRecordingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
			if (SlateIM::CheckBox(bUseRecordingVerbosityFilter, {.Label = TEXT("Use recording verbosity filter")}))
			{
				// Persist through UVisualLoggerSettings so the config UPROPERTY mirror stays in sync with the runtime atomic.
				GetMutableDefault<UVisualLoggerSettings>()->SetUseVerbosityFilterWhenRecording(bUseRecordingVerbosityFilter);
			}
#endif

#if UE_DEBUG_RENDERING_ENABLED
			bool bUseRenderingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRendering();
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			if (SlateIM::CheckBox(bUseRenderingVerbosityFilter, {.Label = TEXT("Use rendering verbosity filter")}))
			{
				// Persist through UVisualLoggerUserSettings; the setter writes EditorPerProjectUserSettings.ini and mirrors into the runtime atomic.
				GetMutableDefault<UVisualLoggerUserSettings>()->SetUseVerbosityFilterWhenRendering(bUseRenderingVerbosityFilter);
			}
#endif
		}
		SlateIM::EndHorizontalStack();

		// Bulk-apply panel: per-arm verbosity combo + Apply, plus enable/disable record/render and label buttons over the filtered subset.
		const bool bHasFilteredRows = !FilteredIndices.IsEmpty();

		DrawSectionHeader(TEXT("Bulk apply (to filtered rows)"));

#if UE_DEBUG_RECORDING_ENABLED
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
		SlateIM::BeginHorizontalStack();
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(ArmLabelColumnWidth);
			SlateIM::Text(TEXT("Recording:"));

			// Verbosity combo + Apply: gated by the primary toggle; the cap is ignored at runtime when the toggle is off.
			if (!bRecordingVerbosityActive)
			{
				SlateIM::BeginDisabledState();
			}
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			SlateIM::MinWidth(VerbosityColumnWidth);
			// bForceRefresh=false: option list is constant; passing true would discard in-flight clicks (see ComboBox_Impl).
			SlateIM::ComboBox(VerbosityOptions, BulkRecordingVerbosityIndex, false);

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Apply verbosity"), {.bEnabled = bHasFilteredRows}))
			{
				ApplyBulkRecordingVerbosity(BulkRecordingVerbosityIndex);
			}
			if (!bRecordingVerbosityActive)
			{
				SlateIM::EndDisabledState();
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Enable all"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredShouldRecord(true);
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Disable all"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredShouldRecord(false);
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Enable labels"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredRecordLabel(true);
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Disable labels"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredRecordLabel(false);
			}
		}
		SlateIM::EndHorizontalStack();
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
		SlateIM::BeginHorizontalStack();
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(ArmLabelColumnWidth);
			SlateIM::Text(TEXT("Rendering:"));

			if (!bRenderingVerbosityActive)
			{
				SlateIM::BeginDisabledState();
			}
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			SlateIM::MinWidth(VerbosityColumnWidth);
			// See the recording-arm comment above for why bForceRefresh is hard-coded to false.
			SlateIM::ComboBox(VerbosityOptions, BulkRenderingVerbosityIndex, false);

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Apply verbosity"), {.bEnabled = bHasFilteredRows}))
			{
				ApplyBulkRenderingVerbosity(BulkRenderingVerbosityIndex);
			}
			if (!bRenderingVerbosityActive)
			{
				SlateIM::EndDisabledState();
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Enable all"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredShouldRender(true);
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Disable all"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredShouldRender(false);
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Enable labels"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredRenderLabel(true);
			}

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			if (SlateIM::Button(TEXT("Disable labels"), {.bEnabled = bHasFilteredRows}))
			{
				SetAllFilteredRenderLabel(false);
			}
		}
		SlateIM::EndHorizontalStack();
#endif // UE_DEBUG_RENDERING_ENABLED

		// Pinned column header.
		// Icon brushes are all from StarshipCoreStyle (runtime-available); editor-only brushes (Animation.Record, Icons.Comment) would resolve to a placeholder in cooked builds.
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Padding(FMargin(2.0f, 4.0f));
		SlateIM::BeginHorizontalStack();
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(NameColumnWidth);
			SlateIM::Text(TEXT("Category"));

#if UE_DEBUG_RECORDING_ENABLED
			constexpr FLinearColor RecordingIconColor(0.85f, 0.20f, 0.20f, 1.0f);
			SlateIM::AutoSize();
			SlateIM::HAlign(HAlign_Center);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(HeaderOnOffCellPadding);
			SlateIM::SetToolTip(TEXT("Recording: should record (per-category)"));
			SlateIM::Image(FName(TEXT("Icons.FilledCircle")), FSlateColor(RecordingIconColor), HeaderIconSize);

			SlateIM::AutoSize();
			SlateIM::HAlign(HAlign_Center);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(VerbosityColumnWidth);
			SlateIM::Text(TEXT("Recording verbosity"));

			SlateIM::AutoSize();
			SlateIM::HAlign(HAlign_Center);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(HeaderLabelCellPadding);
			SlateIM::SetToolTip(TEXT("Recording: emit formatted label on the recorded entry"));
			SlateIM::Image(FName(TEXT("Icons.Tag")), {.DesiredSize = HeaderIconSize});
#endif

#if UE_DEBUG_RENDERING_ENABLED
			SlateIM::AutoSize();
			SlateIM::HAlign(HAlign_Center);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(HeaderOnOffCellPadding);
			SlateIM::SetToolTip(TEXT("Display: should render shape (per-category)"));
			SlateIM::Image(FName(TEXT("Icons.Visible")), {.DesiredSize = HeaderIconSize});

			SlateIM::AutoSize();
			SlateIM::HAlign(HAlign_Center);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(VerbosityColumnWidth);
			SlateIM::Text(TEXT("Rendering verbosity"));

			SlateIM::AutoSize();
			SlateIM::HAlign(HAlign_Center);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Padding(HeaderLabelCellPadding);
			SlateIM::SetToolTip(TEXT("Display: emit formatted label on the rendered shape"));
			SlateIM::Image(FName(TEXT("Icons.Tag")), {.DesiredSize = HeaderIconSize});
#endif
		}
		SlateIM::EndHorizontalStack();

		// Category list inside an explicit ScrollBox: scroll-bar visibility resolves
		// against the scroll-box viewport on the first frame (the STreeView-based
		// BeginTable defers it until a layout invalidation, hence the resize-to-show
		// bug seen in earlier iterations of this debug surface).
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::VAlign(VAlign_Fill);
		SlateIM::Fill();
		SlateIM::BeginScrollBox();
		{
			// Per-row combos pass bForceRefresh=false: option list is constant, and SlateIM re-syncs the selected index automatically.
			// Passing true would discard in-flight clicks and reassert the prior index (caused the "verbosity resets to NoLogging on auto-refresh" bug previously).
			for (const int32 EntryIndex : FilteredIndices)
			{
				if (!Entries.IsValidIndex(EntryIndex))
				{
					continue;
				}
				FFilterEntry& Entry = Entries[EntryIndex];

				SlateIM::HAlign(HAlign_Fill);
				SlateIM::Padding(FMargin(2.0f, 1.0f));
				SlateIM::BeginHorizontalStack();
				{
					SlateIM::AutoSize();
					SlateIM::VAlign(VAlign_Center);
					SlateIM::MinWidth(NameColumnWidth);
					SlateIM::Text(Entry.DisplayName);

#if UE_DEBUG_RECORDING_ENABLED
					// Row uses Row*CellPadding (sized for the 20 px Checkbox) so cells match the 40 px header columns built with HeaderOnOffCellPadding (sized for the 16 px SImage).
					SlateIM::AutoSize();
					SlateIM::HAlign(HAlign_Center);
					SlateIM::VAlign(VAlign_Center);
					SlateIM::Padding(RowOnOffCellPadding);
					if (SlateIM::CheckBox(Entry.bShouldRecord))
					{
						FVisualLogger::SetCategoryShouldRecord(Entry.CategoryName, Entry.bShouldRecord);
					}

					if (!bRecordingVerbosityActive)
					{
						SlateIM::BeginDisabledState();
					}
					SlateIM::AutoSize();
					SlateIM::VAlign(VAlign_Center);
					SlateIM::MinWidth(VerbosityColumnWidth);
					if (SlateIM::ComboBox(VerbosityOptions, Entry.RecordingVerbosityIndex, false))
					{
						FVisualLogger::SetCategoryRecordingVerbosity(Entry.CategoryName, OptionIndexToVerbosity(Entry.RecordingVerbosityIndex));
					}
					if (!bRecordingVerbosityActive)
					{
						SlateIM::EndDisabledState();
					}

					SlateIM::AutoSize();
					SlateIM::HAlign(HAlign_Center);
					SlateIM::VAlign(VAlign_Center);
					SlateIM::Padding(RowLabelCellPadding);
					if (SlateIM::CheckBox(Entry.bRecordLabel))
					{
						FVisualLogger::SetCategoryRecordLabel(Entry.CategoryName, Entry.bRecordLabel);
					}
#endif

#if UE_DEBUG_RENDERING_ENABLED
					SlateIM::AutoSize();
					SlateIM::HAlign(HAlign_Center);
					SlateIM::VAlign(VAlign_Center);
					SlateIM::Padding(RowOnOffCellPadding);
					if (SlateIM::CheckBox(Entry.bShouldRender))
					{
						FVisualLogger::SetCategoryShouldRender(Entry.CategoryName, Entry.bShouldRender);
					}

					if (!bRenderingVerbosityActive)
					{
						SlateIM::BeginDisabledState();
					}
					SlateIM::AutoSize();
					SlateIM::VAlign(VAlign_Center);
					SlateIM::MinWidth(VerbosityColumnWidth);
					if (SlateIM::ComboBox(VerbosityOptions, Entry.RenderingVerbosityIndex, false))
					{
						FVisualLogger::SetCategoryRenderingVerbosity(Entry.CategoryName, OptionIndexToVerbosity(Entry.RenderingVerbosityIndex));
					}
					if (!bRenderingVerbosityActive)
					{
						SlateIM::EndDisabledState();
					}

					SlateIM::AutoSize();
					SlateIM::HAlign(HAlign_Center);
					SlateIM::VAlign(VAlign_Center);
					SlateIM::Padding(RowLabelCellPadding);
					if (SlateIM::CheckBox(Entry.bRenderLabel))
					{
						FVisualLogger::SetCategoryRenderLabel(Entry.CategoryName, Entry.bRenderLabel);
					}
#endif
				}
				SlateIM::EndHorizontalStack();
			}
		}
		SlateIM::EndScrollBox();
	}
	SlateIM::EndVerticalStack();
}

void FVisualDebugControlPanel::DrawDebugDrawTab()
{
	using namespace UE::VisualLogger::Private::ControlPanel;
	using namespace UE::DebugDraw::CVarNames;

	// Surfaces every CVar declared in DebugDrawCVarNames.h, grouped by section.
	// Names resolve at compile time, but FindConsoleVariable can return null pre-load; row helpers then show "(unavailable)".
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::Fill();
	SlateIM::BeginScrollBox();
	{
		// Top-level group 1: DrawDebug* helpers (engine-side gameplay API in Engine/DrawDebugHelpers.cpp).
		// Single toggle here gates the fast-path migration; the rest of the tab is the UE::DebugDraw plugin's own knobs.
		DrawSectionHeader(TEXT("DrawDebug* helpers (engine-side gameplay API)"));

		// Same IDebugDrawShapeSink dependency as the vislog.UseShaderPipeline counterpart.
		// Runtime guard in DrawDebugHelpers.cpp::TryGetShaderPipelineSink already returns nullptr and the LineBatcher fallback handles the call; disable the row so the dependency is visible.
		const bool bShapeSinkAvailable = IModularFeatures::Get().IsModularFeatureAvailable(IDebugDrawShapeSink::GetModularFeatureName());
		if (!bShapeSinkAvailable)
		{
			SlateIM::BeginDisabledState();
		}

		DrawCVarBoolRow(TEXT("DrawDebugHelpers.UseShaderPipeline"), TEXT("Use shader pipeline"));
		if (!bShapeSinkAvailable)
		{
			SlateIM::EndDisabledState();

			// Inline note so the disabled state is self-explanatory; the user otherwise sees a grayed-out toggle with no context.
			SlateIM::HAlign(HAlign_Fill);
			SlateIM::Padding(FMargin(CVarLabelColumnWidth, 0.f, 0.f, 2.f));
			SlateIM::Text(TEXT("(no IDebugDrawShapeSink registered - DebugDraw plugin unavailable)"));
		}

		DrawSectionSeparator();

		// Top-level group 2: UE::DebugDraw plugin (the shader-pipeline backend the helpers above route into).
		// Pool capacity, per-shape render quality, and the shader-text glyph pipeline; subsections demote so the hierarchy reads "plugin -> sub-category" at a glance.
		DrawSectionHeader(TEXT("UE::DebugDraw plugin (performance knobs)"));

		DrawSubsectionHeader(TEXT("Capacity / primary toggle"));
		DrawCVarBoolRow(Enabled,    TEXT("Enabled"));
		DrawCVarBoolRow(AutoShrink, TEXT("Auto-shrink"));
		// Buffer caps: TOptional Max stays unset so the spinbox grows to whatever the project wants without being clamped by the UI.
		DrawCVarIntRow(MaxLines,     TEXT("Max lines"),     TOptional<int32>(0));
		DrawCVarIntRow(MaxTriangles, TEXT("Max triangles"), TOptional<int32>(0));

		DrawSubsectionHeader(TEXT("Render quality"));
		// SegmentMultiplier scales the segment count of curved primitives; 0.25 is the lowest the engine respects.
		// 2.0 is the practical upper band (above it the SphereMaxSides cap binds anyway); bounds match the RewindDebugger scalability menu, console users can override.
		DrawCVarFloatRow(SegmentMultiplier,   TEXT("Segment multiplier"), TOptional<float>(0.25f), TOptional<float>(2.0f));
		// SphereMaxSides hard-caps the UV-grid sphere's segment count (cost grows quadratically).
		// Bounds come from UE::DebugDraw::CVarNames so the slider stays in sync with the VLog/DrawDebug call-site cap.
		DrawCVarIntRow(SphereMaxSides,        TEXT("Sphere max sides"),   TOptional<int32>(UE::DebugDraw::SphereMaxSidesUserFloor), TOptional<int32>(UE::DebugDraw::SphereMaxSidesUserCeiling));
		DrawCVarBoolRow(TransparencyEnabled,  TEXT("Transparency enabled"));
		DrawCVarBoolRow(WorldDepthEnabled,    TEXT("World-depth enabled"));
		DrawCVarBoolRow(SolidOutline,         TEXT("Solid outline"));
		DrawCVarBoolRow(SortTranslucent,      TEXT("Sort translucent"));
		// Triangle PS face-normal fake-lighting strength. 0 = flat unlit (matches legacy LineBatcher mesh path for parity validation); 0.3 = readability default; 1 = full Lambert.
		DrawCVarFloatRow(FakeLightingAmplitude, TEXT("Fake lighting amplitude"), TOptional<float>(0.0f), TOptional<float>(1.0f));

		DrawSubsectionHeader(TEXT("Shader-text pipeline"));
		DrawCVarBoolRow(TextEnabled,            TEXT("Text enabled"));
		DrawCVarIntRow(TextMaxGlyphs,           TEXT("Text max glyphs"), TOptional<int32>(0));
		DrawCVarFloatRow(TextMaxDistance,       TEXT("Text max distance"), TOptional<float>(0.f));
		DrawCVarFloatRow(TextFontSize,          TEXT("Text font size"),    TOptional<float>(1.f));

		// Glyph atlas is baked once at module init; FontSize changes only take effect after an explicit rebake.
		// Button forwards to UE.DebugDraw.Text.ReBakeGlyphTable (game-thread marshalled inside).
		// Disabled when the command is unregistered so the user sees feedback instead of a silent no-op.
		IConsoleCommand* ReBakeCmd = nullptr;
		if (IConsoleObject* ReBakeObject = IConsoleManager::Get().FindConsoleObject(TEXT("UE.DebugDraw.Text.ReBakeGlyphTable")))
		{
			ReBakeCmd = ReBakeObject->AsCommand();
		}
		const bool bReBakeAvailable = (ReBakeCmd != nullptr);
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Padding(FMargin(0.f, 2.f));
		SlateIM::BeginHorizontalStack();
		{
			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::MinWidth(CVarLabelColumnWidth);
			SlateIM::Text(TEXT("Glyph atlas"));

			SlateIM::AutoSize();
			SlateIM::VAlign(VAlign_Center);
			SlateIM::SetToolTip(bReBakeAvailable
				? TEXT("Re-bake the bitmap glyph atlas at the current UE.DebugDraw.Text.FontSize. Stop emitting UE::DebugDraw::Text() submissions before pressing - the bake mutates the table in place.")
				: TEXT("UE.DebugDraw.Text.ReBakeGlyphTable is not registered; the DebugDraw module may be unloaded or built without text-rendering support."));
			if (SlateIM::Button(TEXT("Re-bake glyph table"), {.bEnabled = bReBakeAvailable}))
			{
				ReBakeCmd->Execute({}, nullptr, *GLog);
			}
		}
		SlateIM::EndHorizontalStack();

		DrawCVarFloatRow(TextWdTrSortThreshold, TEXT("Text WdTr sort threshold"));
		DrawCVarBoolRow(TextLogStats,           TEXT("Text log stats"));
	}
	SlateIM::EndScrollBox();
}

#endif // UE_VISUAL_DEBUG_CONTROL_PANEL_ENABLED
