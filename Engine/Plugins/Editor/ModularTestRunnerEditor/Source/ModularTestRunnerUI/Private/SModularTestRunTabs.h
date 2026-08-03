// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

#include "E2E/MTFEnv.h"
#include "ModularTestLiveEvents.h"
#include "ModularTestLiveStatus.h"
#include "ModularTestRunnerUICore.h"
#include "Widgets/SCompoundWidget.h"

class ITableRow;
class SHorizontalBox;
class STableViewBase;
class SWidgetSwitcher;
struct FSlateBrush;
template <typename ItemType> class STreeView;

struct FModularTestRunTabConfig
{
	int32 CheckedTestCount = 0;
	int32 RunCount = 1;
	EMTFBackend Backend = EMTFBackend::InProcess;
};

// Per-manifest-row run results, accumulated across passes; the merged status is fail-sticky like the tree's.
struct FModularTestRunRowState
{
	EAutomationState MergedStatus = EAutomationState::NotRun;
	EAutomationState LatestStatus = EAutomationState::NotRun;
	bool bHasWarnings = false;
	double DurationSeconds = 0.0;
	int32 CompletionCount = 0;
	TArray<FTestLogMessage> Entries;
};

// A log row's filter class: milestones read as phase progress, and a warn row is never filtered away.
enum class EModularTestRunLogKind : uint8
{
	Phase,
	Milestone,
	Pass,
	Warn,
	Skip,
	Fail
};

// One structured run-log row, stamped once at receipt; a test completion's entries ride as children.
struct FModularTestRunLogNode
{
	FString TimeStamp;
	EAutomationEventType Severity = EAutomationEventType::Info;
	EModularTestRunLogKind Kind = EModularTestRunLogKind::Phase;
	FString Text;
	FString BroadcastKey;
	bool bDefaultExpanded = false;
	TArray<TSharedPtr<FModularTestRunLogNode>> Children;
};

// Warn counts passing tests with warning entries, matching the executor's tally; xpass still lands in Failed here.
struct FModularTestRunTabTally
{
	int32 Passed = 0;
	int32 Warned = 0;
	int32 Failed = 0;
	int32 Skipped = 0;
	int32 NotRun = 0;
	int32 Excluded = 0;
};

class SModularTestRunTabs : public SCompoundWidget
{
public:
	DECLARE_DELEGATE(FOnStopRunRequested);

	SLATE_BEGIN_ARGS(SModularTestRunTabs) {}
		SLATE_NAMED_SLOT(FArguments, TestsContent)
		SLATE_EVENT(FOnStopRunRequested, OnStopRunRequested)
	SLATE_END_ARGS()

	MODULARTESTRUNNERUI_API void Construct(const FArguments& InArgs);

	MODULARTESTRUNNERUI_API void AddRunTab(const FModularTestRunTabConfig& Config, const ModularTestRunnerUICore::FRunManifest& Manifest = ModularTestRunnerUICore::FRunManifest());
	MODULARTESTRUNNERUI_API void RouteTestState(const ModularTestRunnerUICore::FRunTestState& State);
	MODULARTESTRUNNERUI_API void RoutePhaseEvent(const FModularTestPhaseEvent& Event);
	MODULARTESTRUNNERUI_API void UpdateLiveProgress(const FModularTestLiveStatus& Snapshot);
	MODULARTESTRUNNERUI_API void FreezeLiveTab();
	bool HasLiveTabSeenRun() const;

private:
	// The test companion drives the tab handlers directly and reads entry state, without Slate input simulation.
	friend class FModularTestRunTabsTestAccessor;

	// A suite-group node when RowIndex is unset; otherwise one manifest row.
	struct FManifestTreeItem
	{
		FString GroupLabel;
		int32 RowIndex = INDEX_NONE;
		TArray<TSharedPtr<FManifestTreeItem>> Children;
	};

	// No back-pointer to the panel widget: the panel's attribute payloads hold the entry strongly, so an owning pointer here would close a reference cycle.
	struct FRunTabEntry
	{
		FModularTestRunTabConfig Config;
		ModularTestRunnerUICore::FRunManifest Manifest;

		// Routing identity for live events: only keys this run dispatched may mutate the tab.
		TSet<FString> DispatchedKeys;
		TSet<FString> ManifestPlugins;

		TArray<TSharedPtr<FManifestTreeItem>> ManifestTreeRoots;
		TMap<FString, TSharedPtr<FManifestTreeItem>> TreeItemsByRegisteredPath;

		// The last running snapshot this tab consumed; frozen tabs keep their final copy.
		FModularTestLiveStatus LiveSnapshot;

		// Stamped once at RunCompleted, so a sub-poll-gap run still reads the executor's own outcome and duration.
		EModularTestPhaseOutcome TerminalOutcome = EModularTestPhaseOutcome::Completed;
		double TerminalDurationSeconds = 0.0;
		bool bHasTerminalOutcome = false;

		FModularTestRunTabTally CachedTally;
		bool bTallyDirty = true;

		TWeakPtr<STreeView<TSharedPtr<FManifestTreeItem>>> ManifestTreeView;

		TArray<TSharedPtr<FModularTestRunLogNode>> LogNodes;
		TArray<TSharedPtr<FModularTestRunLogNode>> FilteredLogNodes;

		// Counts groups plus their entry children; the ring caps allocations, not just top-level rows.
		int32 LogNodeBudgetCount = 0;
		int32 LogPhaseCount = 0;
		int32 LogPassCount = 0;
		int32 LogWarnCount = 0;
		int32 LogSkipCount = 0;
		int32 LogFailCount = 0;

		// The tree owns the per-test results, so the log defaults to what the tree cannot explain: failures and progress.
		bool bShowPhases = true;
		bool bShowFailures = true;
		bool bShowPasses = false;
		bool bShowSkips = false;
		FString LogScopeKey;

		TWeakPtr<STreeView<TSharedPtr<FModularTestRunLogNode>>> LogTreeView;

		FString Label;
		FText HeaderText;
		TMap<FString, FModularTestRunRowState> RowStates;
		int32 CompletedTests = 0;
		int32 TotalTests = 0;
		FString PhaseDisplayName;
		double LiveStartSeconds = 0.0;
		double FrozenElapsedSeconds = 0.0;
		bool bAdoptedRunStart = false;
		bool bIsLive = true;
		bool bHasSeenRunningSnapshot = false;
	};

	using FRunTabEntryRef = TSharedRef<FRunTabEntry>;

	TSharedRef<SWidget> BuildRunTabPanel(const FRunTabEntryRef& Entry);
	TSharedRef<SWidget> BuildManifestTree(const FRunTabEntryRef& Entry);
	TSharedRef<ITableRow> OnGenerateManifestRow(TSharedPtr<FManifestTreeItem> Item, const TSharedRef<STableViewBase>& OwnerTable, FRunTabEntryRef Entry);
	void OnGetManifestChildren(TSharedPtr<FManifestTreeItem> Item, TArray<TSharedPtr<FManifestTreeItem>>& OutChildren) const;
	void OnManifestSelectionChanged(TSharedPtr<FManifestTreeItem> Item, ESelectInfo::Type SelectInfo, FRunTabEntryRef Entry);
	static void BuildManifestTreeItems(const FRunTabEntryRef& Entry);

	TSharedRef<SWidget> BuildRunLog(const FRunTabEntryRef& Entry);
	TSharedRef<ITableRow> OnGenerateLogRow(TSharedPtr<FModularTestRunLogNode> Node, const TSharedRef<STableViewBase>& OwnerTable);
	void OnGetLogChildren(TSharedPtr<FModularTestRunLogNode> Node, TArray<TSharedPtr<FModularTestRunLogNode>>& OutChildren) const;
	MODULARTESTRUNNERUI_API void OnLogKindToggled(ECheckBoxState NewState, FRunTabEntryRef Entry, EModularTestRunLogKind Kind);
	MODULARTESTRUNNERUI_API static int32 GetLogKindCount(const FRunTabEntry& Entry, EModularTestRunLogKind Kind);
	static bool IsLogKindShown(const FRunTabEntry& Entry, EModularTestRunLogKind Kind);
	MODULARTESTRUNNERUI_API FReply OnLogKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent, FRunTabEntryRef Entry) const;
	TSharedPtr<SWidget> OnLogContextMenuOpening(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API void CopySelectedLogRows(FRunTabEntryRef Entry) const;
	FString BuildSelectedLogText(const FRunTabEntryRef& Entry) const;
	MODULARTESTRUNNERUI_API static void SetLogScope(const FRunTabEntryRef& Entry, const FString& BroadcastKey);
	static FModularTestRunTabTally ComputeRunTabTally(const FRunTabEntry& Entry);
	MODULARTESTRUNNERUI_API static const FModularTestRunTabTally& ResolveRunTabTally(const FRunTabEntryRef& Entry);
	static void AppendLogNode(const FRunTabEntryRef& Entry, const TSharedPtr<FModularTestRunLogNode>& Node);
	static void AccumulateLogKind(const FRunTabEntryRef& Entry, EModularTestRunLogKind Kind, int32 Delta);
	MODULARTESTRUNNERUI_API static void EvictExcessLogNodes(const FRunTabEntryRef& Entry, int32 MaxNodes, int32 EvictionChunk);
	static void RefreshFilteredLogNodes(const FRunTabEntryRef& Entry);
	static bool DoesLogNodePass(const FRunTabEntry& Entry, const FModularTestRunLogNode& Node);

	void RebuildTabStrip();
	TSharedPtr<FRunTabEntry> FindLiveEntry() const;

	void SelectTestsTab();
	void SelectRunTab(const FRunTabEntryRef& Entry);
	MODULARTESTRUNNERUI_API bool CanCloseRunTab(FRunTabEntryRef Entry) const;
	void CloseRunTab(FRunTabEntryRef Entry);

	MODULARTESTRUNNERUI_API EVisibility GetTabStripVisibility() const;
	ECheckBoxState GetTestsTabCheckState() const;
	MODULARTESTRUNNERUI_API void OnTestsTabSelected(ECheckBoxState NewState);
	ECheckBoxState GetRunTabCheckState(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API void OnRunTabSelected(ECheckBoxState NewState, FRunTabEntryRef Entry);
	MODULARTESTRUNNERUI_API FReply OnCloseTabClicked(FRunTabEntryRef Entry);
	MODULARTESTRUNNERUI_API FText GetRunTabProgressText(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API EVisibility GetRunTabProgressVisibility(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API FText GetRunTabElapsedText(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API FText GetRunTabOutcomeText(FRunTabEntryRef Entry) const;
	FSlateColor GetRunTabOutcomeColor(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API EVisibility GetRunTabOutcomeVisibility(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API const FSlateBrush* GetRunTabOutcomeBrush(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API EVisibility GetStopButtonVisibility(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API FReply OnStopClicked();

	TSharedPtr<SHorizontalBox> TabStrip;
	TSharedPtr<SWidgetSwitcher> ContentSwitcher;
	TArray<FRunTabEntryRef> RunTabEntries;
	int32 NextRunOrdinal = 1;
	FOnStopRunRequested OnStopRunRequested;
};

#endif // WITH_MODULAR_TEST_RUNNER
