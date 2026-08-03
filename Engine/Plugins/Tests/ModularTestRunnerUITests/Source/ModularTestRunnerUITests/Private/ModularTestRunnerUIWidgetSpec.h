// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularSpec.h"
#include "ModularTest.h"

#if WITH_MODULAR_TEST_RUNNER
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Styling/SlateTypes.h"
#include "SModularTestRunConfigDialog.h"
#include "SModularTestRunnerWindow.h"
#include "SModularTestRunTabs.h"
#endif // WITH_MODULAR_TEST_RUNNER

#include "ModularTestRunnerUIWidgetSpec.generated.h"

class FModularTestViewModel;
class SCheckBox;
class SWindow;

#if WITH_MODULAR_TEST_RUNNER

// The runner window befriends this class so tests inject live-status state and drive its private handlers directly, without Slate input simulation.
class FModularTestRunnerWindowTestAccessor
{
public:
	static FModularTestViewModel* GetViewModel(const SModularTestRunnerWindow& Window);
	static FText OnGetCheckedTestsCount(const SModularTestRunnerWindow& Window);
	static FReply OnClickRunButton(SModularTestRunnerWindow& Window);
	static FText GetRunButtonLabel(const SModularTestRunnerWindow& Window);
	static bool IsRunButtonEnabled(const SModularTestRunnerWindow& Window);
	static FSlateColor GetRunAutomationIconColor(const SModularTestRunnerWindow& Window);
	static ECheckBoxState GetCheckState(const SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static ECheckBoxState GetAllItemsCheckState(const SModularTestRunnerWindow& Window);
	static FTestItemPtr GetSelectedItem(const SModularTestRunnerWindow& Window);
	static const TArray<FTestItemPtr>& GetFilteredRootItems(const SModularTestRunnerWindow& Window);
	static const TArray<TSharedRef<FTestLogMessage>>& GetMessageLogs(const SModularTestRunnerWindow& Window);
	static UObject* GetSelectedDetailsObject(const SModularTestRunnerWindow& Window);
	static bool DoesItemPassFilter(const SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static bool IsDetailsPanelVisible(const SModularTestRunnerWindow& Window);
	static EVisibility GetDetailsPanelVisibility(const SModularTestRunnerWindow& Window);
	static TSharedPtr<SCheckBox> GetDetailsToggleCheckbox(const SModularTestRunnerWindow& Window);

	static void SetCheckStateForAllItems(SModularTestRunnerWindow& Window, bool bCheckAllItems);
	static void OnAllItemsCheckStateChanged(SModularTestRunnerWindow& Window, ECheckBoxState NewState);
	static void OnItemDoubleClicked(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static void OnSelectionChanged(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static void OnFilterTextChanged(SModularTestRunnerWindow& Window, const FText& FilterText);
	static void ToggleDetailsPanel(SModularTestRunnerWindow& Window);

	static TSharedRef<ITableRow> GenerateItemRow(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static TSharedPtr<SWidget> GetTreeHeaderRow(const SModularTestRunnerWindow& Window);
	static void SetTreeSelection(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static TSharedPtr<SWidget> OnContextMenuOpening(const SModularTestRunnerWindow& Window);
	static void SetLogSelection(SModularTestRunnerWindow& Window, const TSharedRef<FTestLogMessage>& Message);
	static TSharedPtr<SWidget> OnLogContextMenuOpening(const SModularTestRunnerWindow& Window);
	static void CopySelectedLogMessages(const SModularTestRunnerWindow& Window);
	static FReply OnLogListKeyDown(const SModularTestRunnerWindow& Window, const FKeyEvent& KeyEvent);

	static void PauseLiveStatusPolling(SModularTestRunnerWindow& Window);
	static void SetLiveStatusSnapshot(SModularTestRunnerWindow& Window, const FModularTestLiveStatus& Snapshot);
	static void ApplyLiveStatusSnapshot(SModularTestRunnerWindow& Window, const FModularTestLiveStatus& Snapshot);
	static void SetCancelRequested(SModularTestRunnerWindow& Window, bool bCancelRequested);
	static FText GetLiveStatusHeadline(const SModularTestRunnerWindow& Window);
	static FText GetLiveStatusDetailText(const SModularTestRunnerWindow& Window);
	static EVisibility GetLiveStatusRowVisibility(const SModularTestRunnerWindow& Window);
	static EVisibility GetLiveStatusBudgetVisibility(const SModularTestRunnerWindow& Window);
	static EVisibility GetLiveStatusDetailVisibility(const SModularTestRunnerWindow& Window);
	static TOptional<float> GetLiveStatusBudgetFraction(const SModularTestRunnerWindow& Window);
	static FSlateColor GetLiveStatusBudgetColor(const SModularTestRunnerWindow& Window);
	static EVisibility GetLiveTestRowVisibility(const SModularTestRunnerWindow& Window, const FString& ItemRegisteredPath);
	static EVisibility GetLiveSuiteRowVisibility(const SModularTestRunnerWindow& Window, const FString& SuiteDisplayName);
	static FText GetLiveRowElapsedText(const SModularTestRunnerWindow& Window);

	static void OpenRunConfigDialog(SModularTestRunnerWindow& Window);
	static TSharedPtr<SWindow> GetRunConfigWindow(const SModularTestRunnerWindow& Window);
	static void HandleRunConfigAccepted(SModularTestRunnerWindow& Window);
	static TSharedPtr<SModularTestRunTabs> GetRunTabs(const SModularTestRunnerWindow& Window);

	// Nothing else reaches the viewmodel's run flag without dispatching a real run, and the Stop path only exists while it is set.
	static void SetViewModelRunning(SModularTestRunnerWindow& Window, bool bRunning);

	// The window destructor cancels the runner via its viewmodel; detach it at teardown so tests do not cancel their own live run.
	static void ReleaseViewModel(SModularTestRunnerWindow& Window);
};

// The run tabs widget befriends this class so tests drive its tab handlers directly and read entry state, without Slate input simulation.
class FModularTestRunTabsTestAccessor
{
public:
	static int32 GetRunTabCount(const SModularTestRunTabs& Tabs);
	static int32 GetActiveSwitcherIndex(const SModularTestRunTabs& Tabs);
	static EVisibility GetTabStripVisibility(const SModularTestRunTabs& Tabs);
	static bool IsRunTabLive(const SModularTestRunTabs& Tabs, int32 EntryIndex);
	static FString GetRunTabLabel(const SModularTestRunTabs& Tabs, int32 EntryIndex);
	static FText GetRunTabHeaderText(const SModularTestRunTabs& Tabs, int32 EntryIndex);
	static FText GetRunTabProgressText(const SModularTestRunTabs& Tabs, int32 EntryIndex);
	static bool CanCloseRunTab(const SModularTestRunTabs& Tabs, int32 EntryIndex);
	static void ClickCloseRunTab(SModularTestRunTabs& Tabs, int32 EntryIndex);
	static void SelectRunTab(SModularTestRunTabs& Tabs, int32 EntryIndex);
	static void SelectTestsTab(SModularTestRunTabs& Tabs);
	static EVisibility GetStopButtonVisibility(const SModularTestRunTabs& Tabs, int32 EntryIndex);
	static FReply ClickStop(SModularTestRunTabs& Tabs);
	static bool IsStopRunRequestedBound(const SModularTestRunTabs& Tabs);
};

// The dialog befriends this class so tests drive its buttons and controls directly, without Slate input simulation.
class FModularTestRunConfigDialogTestAccessor
{
public:
	static FText GetCheckedTestsSummary(const SModularTestRunConfigDialog& Dialog);
	static int32 GetRunCount(const SModularTestRunConfigDialog& Dialog);
	static void OnRunCountChanged(SModularTestRunConfigDialog& Dialog, int32 NewRunCount);
	static void OnRunCountCommitted(SModularTestRunConfigDialog& Dialog, int32 NewRunCount);
	static bool IsRunEnabled(const SModularTestRunConfigDialog& Dialog);
	static FText GetRunButtonToolTip(const SModularTestRunConfigDialog& Dialog);
	static FReply OnKeyDown(SModularTestRunConfigDialog& Dialog, const FKeyEvent& KeyEvent);
	static FReply OnClickRun(SModularTestRunConfigDialog& Dialog);
	static FReply OnClickCancel(SModularTestRunConfigDialog& Dialog);
};

#endif // WITH_MODULAR_TEST_RUNNER

UCLASS()
class UModularTestRunnerUIWidgetSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void Define() override;
};

// Abstract keeps this fixture out of test discovery; the spec reads it only as a CDO for a run-by-default display name distinct from the smoke test.
UCLASS(Abstract)
class UModularTestRunnerUIFilterLeafTest : public UModularTest
{
	GENERATED_BODY()
};

// Abstract keeps this fixture out of test discovery; the spec reads it only as a CDO for a Server-required test the editor host cannot run.
UCLASS(Abstract)
class UModularTestRunnerUIServerOnlyTest : public UModularTest
{
	GENERATED_BODY()

public:
	virtual EMTFTestContext GetRequiredContext_Implementation() const override;
};

// Abstract keeps this fixture out of test discovery; the spec reads it only as a CDO for a Server-only suite the editor host cannot run.
UCLASS(Abstract)
class UModularTestRunnerUIServerOnlySuite : public UModularTestSuite
{
	GENERATED_BODY()

public:
	virtual EMTFTestContext GetSupportedContexts_Implementation() const override;
};
