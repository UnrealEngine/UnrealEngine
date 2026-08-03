// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunnerUIWidgetSpec.h"
#include "ModularTestRunnerUITests.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularTestRunnerUIWidgetSpec)

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestRunnerUICore.h"
#include "ModularTestViewModel.h"
#include "TestItems.h"
#include "TestItemDetails.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IDetailsView.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"

FModularTestViewModel* FModularTestRunnerWindowTestAccessor::GetViewModel(const SModularTestRunnerWindow& Window)
{
	return Window.ViewModel.Get();
}

FText FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(const SModularTestRunnerWindow& Window)
{
	return Window.OnGetCheckedTestsCount();
}

FReply FModularTestRunnerWindowTestAccessor::OnClickRunButton(SModularTestRunnerWindow& Window)
{
	return Window.OnClickRunButton();
}

FText FModularTestRunnerWindowTestAccessor::GetRunButtonLabel(const SModularTestRunnerWindow& Window)
{
	return Window.GetRunButtonLabel();
}

bool FModularTestRunnerWindowTestAccessor::IsRunButtonEnabled(const SModularTestRunnerWindow& Window)
{
	return Window.IsRunButtonEnabled();
}

FSlateColor FModularTestRunnerWindowTestAccessor::GetRunAutomationIconColor(const SModularTestRunnerWindow& Window)
{
	return Window.GetRunAutomationIconColor();
}

ECheckBoxState FModularTestRunnerWindowTestAccessor::GetCheckState(const SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	return Window.GetCheckState(Item);
}

ECheckBoxState FModularTestRunnerWindowTestAccessor::GetAllItemsCheckState(const SModularTestRunnerWindow& Window)
{
	return Window.GetAllItemsCheckState();
}

FTestItemPtr FModularTestRunnerWindowTestAccessor::GetSelectedItem(const SModularTestRunnerWindow& Window)
{
	return Window.SelectedItem;
}

const TArray<FTestItemPtr>& FModularTestRunnerWindowTestAccessor::GetFilteredRootItems(const SModularTestRunnerWindow& Window)
{
	return Window.FilteredRootItems;
}

const TArray<TSharedRef<FTestLogMessage>>& FModularTestRunnerWindowTestAccessor::GetMessageLogs(const SModularTestRunnerWindow& Window)
{
	return Window.MessageLogs;
}

UObject* FModularTestRunnerWindowTestAccessor::GetSelectedDetailsObject(const SModularTestRunnerWindow& Window)
{
	if (Window.DetailsView.IsValid() && Window.DetailsView->GetSelectedObjects().Num() > 0)
	{
		return Window.DetailsView->GetSelectedObjects()[0].Get();
	}

	return nullptr;
}

bool FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(const SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	return Window.DoesItemPassesFilters(Item);
}

bool FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(const SModularTestRunnerWindow& Window)
{
	return Window.bDetailsPanelVisible;
}

EVisibility FModularTestRunnerWindowTestAccessor::GetDetailsPanelVisibility(const SModularTestRunnerWindow& Window)
{
	return Window.GetDetailsPanelVisibility();
}

TSharedPtr<SCheckBox> FModularTestRunnerWindowTestAccessor::GetDetailsToggleCheckbox(const SModularTestRunnerWindow& Window)
{
	return Window.DetailsToggleCheckbox;
}

void FModularTestRunnerWindowTestAccessor::SetCheckStateForAllItems(SModularTestRunnerWindow& Window, bool bCheckAllItems)
{
	Window.SetCheckStateForAllItems(bCheckAllItems);
}

void FModularTestRunnerWindowTestAccessor::OnAllItemsCheckStateChanged(SModularTestRunnerWindow& Window, ECheckBoxState NewState)
{
	Window.OnAllItemsCheckStateChanged(NewState);
}

void FModularTestRunnerWindowTestAccessor::OnItemDoubleClicked(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	Window.OnItemDoubleClicked(Item);
}

void FModularTestRunnerWindowTestAccessor::OnSelectionChanged(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	Window.OnSelectionChanged(Item, ESelectInfo::Direct);
}

void FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(SModularTestRunnerWindow& Window, const FText& FilterText)
{
	Window.OnFilterTextChanged(FilterText);
}

void FModularTestRunnerWindowTestAccessor::ToggleDetailsPanel(SModularTestRunnerWindow& Window)
{
	Window.ToggleDetailsPanel();
}

TSharedRef<ITableRow> FModularTestRunnerWindowTestAccessor::GenerateItemRow(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	return Window.OnGenerateRow(Item, Window.TreeView.ToSharedRef());
}

TSharedPtr<SWidget> FModularTestRunnerWindowTestAccessor::GetTreeHeaderRow(const SModularTestRunnerWindow& Window)
{
	return Window.TreeHeaderRow;
}

void FModularTestRunnerWindowTestAccessor::SetTreeSelection(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	Window.TreeView->ClearSelection();
	Window.TreeView->SetItemSelection(Item, true, ESelectInfo::Direct);
}

TSharedPtr<SWidget> FModularTestRunnerWindowTestAccessor::OnContextMenuOpening(const SModularTestRunnerWindow& Window)
{
	return Window.OnContextMenuOpening();
}

void FModularTestRunnerWindowTestAccessor::SetLogSelection(SModularTestRunnerWindow& Window, const TSharedRef<FTestLogMessage>& Message)
{
	Window.LogListView->SetItemSelection(Message, true, ESelectInfo::Direct);
}

TSharedPtr<SWidget> FModularTestRunnerWindowTestAccessor::OnLogContextMenuOpening(const SModularTestRunnerWindow& Window)
{
	return Window.OnLogContextMenuOpening();
}

void FModularTestRunnerWindowTestAccessor::CopySelectedLogMessages(const SModularTestRunnerWindow& Window)
{
	Window.CopySelectedLogMessages();
}

FReply FModularTestRunnerWindowTestAccessor::OnLogListKeyDown(const SModularTestRunnerWindow& Window, const FKeyEvent& KeyEvent)
{
	return Window.OnLogListKeyDown(FGeometry(), KeyEvent);
}

void FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(SModularTestRunnerWindow& Window)
{
	if (Window.LiveStatusPollHandle.IsValid())
	{
		Window.UnRegisterActiveTimer(Window.LiveStatusPollHandle.ToSharedRef());
		Window.LiveStatusPollHandle.Reset();
	}
}

void FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(SModularTestRunnerWindow& Window, const FModularTestLiveStatus& Snapshot)
{
	Window.LiveStatusSnapshot = Snapshot;
}

void FModularTestRunnerWindowTestAccessor::ApplyLiveStatusSnapshot(SModularTestRunnerWindow& Window, const FModularTestLiveStatus& Snapshot)
{
	Window.ApplyLiveStatusSnapshot(Snapshot);
}

void FModularTestRunnerWindowTestAccessor::SetCancelRequested(SModularTestRunnerWindow& Window, bool bCancelRequested)
{
	Window.bCancelRequested = bCancelRequested;
}

FText FModularTestRunnerWindowTestAccessor::GetLiveStatusHeadline(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveStatusHeadline();
}

FText FModularTestRunnerWindowTestAccessor::GetLiveStatusDetailText(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveStatusDetailText();
}

EVisibility FModularTestRunnerWindowTestAccessor::GetLiveStatusRowVisibility(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveStatusRowVisibility();
}

EVisibility FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetVisibility(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveStatusBudgetVisibility();
}

EVisibility FModularTestRunnerWindowTestAccessor::GetLiveStatusDetailVisibility(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveStatusDetailVisibility();
}

TOptional<float> FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetFraction(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveStatusBudgetFraction();
}

FSlateColor FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetColor(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveStatusBudgetColor();
}

EVisibility FModularTestRunnerWindowTestAccessor::GetLiveTestRowVisibility(const SModularTestRunnerWindow& Window, const FString& ItemRegisteredPath)
{
	return Window.GetLiveTestRowVisibility(ItemRegisteredPath);
}

EVisibility FModularTestRunnerWindowTestAccessor::GetLiveSuiteRowVisibility(const SModularTestRunnerWindow& Window, const FString& SuiteDisplayName)
{
	return Window.GetLiveSuiteRowVisibility(SuiteDisplayName);
}

FText FModularTestRunnerWindowTestAccessor::GetLiveRowElapsedText(const SModularTestRunnerWindow& Window)
{
	return Window.GetLiveRowElapsedText();
}

void FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(SModularTestRunnerWindow& Window)
{
	Window.OpenRunConfigDialog();
}

TSharedPtr<SWindow> FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(const SModularTestRunnerWindow& Window)
{
	return Window.RunConfigWindow.Pin();
}

void FModularTestRunnerWindowTestAccessor::HandleRunConfigAccepted(SModularTestRunnerWindow& Window)
{
	Window.HandleRunConfigAccepted();
}

TSharedPtr<SModularTestRunTabs> FModularTestRunnerWindowTestAccessor::GetRunTabs(const SModularTestRunnerWindow& Window)
{
	return Window.RunTabs;
}

void FModularTestRunnerWindowTestAccessor::SetViewModelRunning(SModularTestRunnerWindow& Window, bool bRunning)
{
	Window.ViewModel->Running = bRunning;
}

void FModularTestRunnerWindowTestAccessor::ReleaseViewModel(SModularTestRunnerWindow& Window)
{
	Window.ViewModel.Reset();
}

int32 FModularTestRunTabsTestAccessor::GetRunTabCount(const SModularTestRunTabs& Tabs)
{
	return Tabs.RunTabEntries.Num();
}

int32 FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(const SModularTestRunTabs& Tabs)
{
	return Tabs.ContentSwitcher->GetActiveWidgetIndex();
}

EVisibility FModularTestRunTabsTestAccessor::GetTabStripVisibility(const SModularTestRunTabs& Tabs)
{
	return Tabs.GetTabStripVisibility();
}

bool FModularTestRunTabsTestAccessor::IsRunTabLive(const SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	return Tabs.RunTabEntries[EntryIndex]->bIsLive;
}

FString FModularTestRunTabsTestAccessor::GetRunTabLabel(const SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	return Tabs.RunTabEntries[EntryIndex]->Label;
}

FText FModularTestRunTabsTestAccessor::GetRunTabHeaderText(const SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	return Tabs.RunTabEntries[EntryIndex]->HeaderText;
}

FText FModularTestRunTabsTestAccessor::GetRunTabProgressText(const SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	return Tabs.GetRunTabProgressText(Tabs.RunTabEntries[EntryIndex]);
}

bool FModularTestRunTabsTestAccessor::CanCloseRunTab(const SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	return Tabs.CanCloseRunTab(Tabs.RunTabEntries[EntryIndex]);
}

void FModularTestRunTabsTestAccessor::ClickCloseRunTab(SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	Tabs.OnCloseTabClicked(Tabs.RunTabEntries[EntryIndex]);
}

void FModularTestRunTabsTestAccessor::SelectRunTab(SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	Tabs.OnRunTabSelected(ECheckBoxState::Checked, Tabs.RunTabEntries[EntryIndex]);
}

void FModularTestRunTabsTestAccessor::SelectTestsTab(SModularTestRunTabs& Tabs)
{
	Tabs.OnTestsTabSelected(ECheckBoxState::Checked);
}

EVisibility FModularTestRunTabsTestAccessor::GetStopButtonVisibility(const SModularTestRunTabs& Tabs, int32 EntryIndex)
{
	return Tabs.GetStopButtonVisibility(Tabs.RunTabEntries[EntryIndex]);
}

FReply FModularTestRunTabsTestAccessor::ClickStop(SModularTestRunTabs& Tabs)
{
	return Tabs.OnStopClicked();
}

bool FModularTestRunTabsTestAccessor::IsStopRunRequestedBound(const SModularTestRunTabs& Tabs)
{
	return Tabs.OnStopRunRequested.IsBound();
}

FText FModularTestRunConfigDialogTestAccessor::GetCheckedTestsSummary(const SModularTestRunConfigDialog& Dialog)
{
	return Dialog.GetCheckedTestsSummary();
}

int32 FModularTestRunConfigDialogTestAccessor::GetRunCount(const SModularTestRunConfigDialog& Dialog)
{
	return Dialog.GetRunCount();
}

void FModularTestRunConfigDialogTestAccessor::OnRunCountChanged(SModularTestRunConfigDialog& Dialog, int32 NewRunCount)
{
	Dialog.OnRunCountChanged(NewRunCount);
}

void FModularTestRunConfigDialogTestAccessor::OnRunCountCommitted(SModularTestRunConfigDialog& Dialog, int32 NewRunCount)
{
	Dialog.OnRunCountCommitted(NewRunCount, ETextCommit::OnEnter);
}

bool FModularTestRunConfigDialogTestAccessor::IsRunEnabled(const SModularTestRunConfigDialog& Dialog)
{
	return Dialog.IsRunEnabled();
}

FText FModularTestRunConfigDialogTestAccessor::GetRunButtonToolTip(const SModularTestRunConfigDialog& Dialog)
{
	return Dialog.GetRunButtonToolTip();
}

FReply FModularTestRunConfigDialogTestAccessor::OnKeyDown(SModularTestRunConfigDialog& Dialog, const FKeyEvent& KeyEvent)
{
	return Dialog.OnKeyDown(FGeometry(), KeyEvent);
}

FReply FModularTestRunConfigDialogTestAccessor::OnClickRun(SModularTestRunConfigDialog& Dialog)
{
	return Dialog.OnClickRun();
}

FReply FModularTestRunConfigDialogTestAccessor::OnClickCancel(SModularTestRunConfigDialog& Dialog)
{
	return Dialog.OnClickCancel();
}

namespace
{
	TSharedPtr<FPluginItem> MakePlugin(const FString& PluginName, EPluginMountState MountState)
	{
		return MakeShared<FPluginItem>(PluginName, MountState, FModularTestUnresolvedPluginRef(PluginName), true);
	}

	TSharedPtr<FSuiteItem> MakeSuiteItem()
	{
		return MakeShared<FSuiteItem>(TEXT("Plugin"), GetDefault<UModularTestRunnerUISuite>());
	}

	TSharedPtr<FTestCaseItem> MakeTestLeaf(const UModularTest* Test)
	{
		return MakeShared<FTestCaseItem>(TEXT("Plugin"), GetDefault<UModularTestRunnerUISuite>(), Test);
	}

	// Only Refresh populates ViewModel->RootItems, so tests hang a controlled suite off the first live registry root.
	TSharedPtr<FSuiteItem> AttachFixtureSuite(const TSharedRef<FModularTestViewModel>& ViewModel)
	{
		ViewModel->Refresh();

		const TArray<FTestItemPtr>& Roots = ViewModel->GetRootItems();
		if (Roots.Num() == 0)
		{
			return nullptr;
		}

		const TSharedPtr<FSuiteItem> Suite = MakeSuiteItem();
		Roots[0]->AddChild(Suite);

		return Suite;
	}

	TSharedPtr<SWidget> FindDescendantWidget(const TSharedRef<SWidget>& Root, const FName WidgetType)
	{
		if (Root->GetType() == WidgetType)
		{
			return Root;
		}

		FChildren* Children = Root->GetChildren();
		if (Children == nullptr)
		{
			return nullptr;
		}

		for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
		{
			if (const TSharedPtr<SWidget> Found = FindDescendantWidget(Children->GetChildAt(ChildIndex), WidgetType))
			{
				return Found;
			}
		}

		return nullptr;
	}

	void CollectDescendantWidgets(const TSharedRef<SWidget>& Root, const FName WidgetType, TArray<TSharedPtr<SWidget>>& OutWidgets)
	{
		if (Root->GetType() == WidgetType)
		{
			OutWidgets.Add(Root);
			return;
		}

		FChildren* Children = Root->GetChildren();
		if (Children == nullptr)
		{
			return;
		}

		for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
		{
			CollectDescendantWidgets(Children->GetChildAt(ChildIndex), WidgetType, OutWidgets);
		}
	}

	// The null-renderer host never runs the prepass that binds Slate attributes, so force one before reading enablement.
	// Unset return distinguishes a row with no checkbox at all from a checkbox that is present but disabled.
	TOptional<bool> GetRowCheckboxEnabled(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
	{
		const TSharedRef<ITableRow> Row = FModularTestRunnerWindowTestAccessor::GenerateItemRow(Window, Item);

		const TSharedPtr<SWidget> CheckBox = FindDescendantWidget(Row->AsWidget(), TEXT("SCheckBox"));
		if (!CheckBox.IsValid())
		{
			return TOptional<bool>();
		}

		CheckBox->SlatePrepass();

		return CheckBox->IsEnabled();
	}

	// The row's own enablement is IsValid-driven, so context-excluded rows render disabled; prepass binds the attribute before the read.
	bool GetRowEnabled(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
	{
		const TSharedRef<ITableRow> Row = FModularTestRunnerWindowTestAccessor::GenerateItemRow(Window, Item);
		const TSharedRef<SWidget> RowWidget = Row->AsWidget();

		RowWidget->SlatePrepass();

		return RowWidget->IsEnabled();
	}

	TSharedPtr<SCheckBox> FindHeaderCheckbox(const SModularTestRunnerWindow& Window)
	{
		const TSharedPtr<SWidget> HeaderRow = FModularTestRunnerWindowTestAccessor::GetTreeHeaderRow(Window);
		if (!HeaderRow.IsValid())
		{
			return nullptr;
		}

		return StaticCastSharedPtr<SCheckBox>(FindDescendantWidget(HeaderRow.ToSharedRef(), TEXT("SCheckBox")));
	}

	// Unset separates a header that carries no all-items checkbox from one whose checkbox is present but disabled.
	TOptional<bool> GetHeaderCheckboxEnabled(const SModularTestRunnerWindow& Window)
	{
		const TSharedPtr<SCheckBox> CheckBox = FindHeaderCheckbox(Window);
		if (!CheckBox.IsValid())
		{
			return TOptional<bool>();
		}

		// The null-renderer host never runs the prepass that binds Slate attributes, so force one before reading enablement.
		CheckBox->SlatePrepass();

		return CheckBox->IsEnabled();
	}

	// FMenuEntryBlock keeps its label in a private member with no public getter, so the label is read off each entry widget's own STextBlock.
	TArray<FString> CollectMenuEntryLabels(const TSharedPtr<SWidget>& Menu)
	{
		TArray<FString> Labels;

		if (!Menu.IsValid())
		{
			return Labels;
		}

		const TSharedPtr<SWidget> MultiBoxWidget = FindDescendantWidget(Menu.ToSharedRef(), TEXT("SMultiBoxWidget"));
		if (!MultiBoxWidget.IsValid())
		{
			return Labels;
		}

		TArray<TSharedPtr<SWidget>> EntryWidgets;
		CollectDescendantWidgets(MultiBoxWidget.ToSharedRef(), TEXT("SMenuEntryBlock"), EntryWidgets);

		for (const TSharedPtr<SWidget>& EntryWidget : EntryWidgets)
		{
			const TSharedPtr<SWidget> LabelText = FindDescendantWidget(EntryWidget.ToSharedRef(), TEXT("STextBlock"));
			if (LabelText.IsValid())
			{
				Labels.Add(StaticCastSharedPtr<STextBlock>(LabelText)->GetText().ToString());
			}
		}

		return Labels;
	}

	TArray<FString> CollectContextMenuEntryLabels(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
	{
		FModularTestRunnerWindowTestAccessor::SetTreeSelection(Window, Item);

		return CollectMenuEntryLabels(FModularTestRunnerWindowTestAccessor::OnContextMenuOpening(Window));
	}

	TArray<FString> CollectLogContextMenuEntryLabels(SModularTestRunnerWindow& Window, const TSharedRef<FTestLogMessage>& Message)
	{
		FModularTestRunnerWindowTestAccessor::SetLogSelection(Window, Message);

		return CollectMenuEntryLabels(FModularTestRunnerWindowTestAccessor::OnLogContextMenuOpening(Window));
	}

	// The clipboard is machine-global, so another process can hold or clear it between the write and the read-back.
	bool TryWriteClipboardMarker(const FString& Marker)
	{
		for (int32 AttemptIndex = 0; AttemptIndex < 2; ++AttemptIndex)
		{
			FPlatformApplicationMisc::ClipboardCopy(*Marker);

			FString Readback;
			FPlatformApplicationMisc::ClipboardPaste(Readback);

			if (Readback == Marker)
			{
				return true;
			}
		}

		return false;
	}

	// The clipboard is machine-global, so a grab by another process between this window's copy and the paste reads empty.
	bool TryReadClipboardText(FString& OutText)
	{
		for (int32 AttemptIndex = 0; AttemptIndex < 2; ++AttemptIndex)
		{
			FPlatformApplicationMisc::ClipboardPaste(OutText);

			if (!OutText.IsEmpty())
			{
				return true;
			}
		}

		return false;
	}

	// The row reads the wall clock every paint, so phase ages are staged relative to now rather than as fixed stamps.
	// Fixtures pause the poll before injecting, so an injected snapshot cannot be overwritten even if the It body yields.
	FModularTestLiveStatus MakeRunningStatus(const FString& PhaseDisplayName, double PhaseAgeSeconds, double PhaseBudgetSeconds)
	{
		const double NowSeconds = FPlatformTime::Seconds();

		FModularTestLiveStatus Status;
		Status.bRunning = true;
		Status.CompletedTests = 2;
		Status.TotalTests = 12;
		Status.PhaseDisplayName = PhaseDisplayName;
		Status.PhaseStartSeconds = NowSeconds - PhaseAgeSeconds;
		Status.PhaseBudgetSeconds = PhaseBudgetSeconds;
		Status.RunStartSeconds = NowSeconds - PhaseAgeSeconds;

		return Status;
	}

	FModularTestRunTabConfig MakeRunTabConfig()
	{
		FModularTestRunTabConfig Config;
		Config.CheckedTestCount = 1;
		Config.RunCount = 1;
		Config.Backend = EMTFBackend::InProcess;
		Config.StartedAt = FDateTime::Now();

		return Config;
	}

	constexpr FStringView DetailsPanelConfigSection = TEXTVIEW("ModularTestRunnerWindow");
	constexpr FStringView DetailsPanelConfigKey = TEXTVIEW("DetailsPanelVisible");

	// The persisted toggle is editor-global, so an It that reads the default has to clear it before the read.
	void ClearPersistedDetailsPanelState()
	{
		GConfig->RemoveKey(DetailsPanelConfigSection.GetData(), DetailsPanelConfigKey.GetData(), GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	// Unset separates a key the toggle never wrote from one it wrote false.
	TOptional<bool> ReadPersistedDetailsPanelState()
	{
		bool bPersisted = false;
		if (GConfig->GetBool(DetailsPanelConfigSection.GetData(), DetailsPanelConfigKey.GetData(), bPersisted, GEditorPerProjectIni))
		{
			return bPersisted;
		}

		return TOptional<bool>();
	}

	void WritePersistedDetailsPanelState(bool bVisible)
	{
		GConfig->SetBool(DetailsPanelConfigSection.GetData(), DetailsPanelConfigKey.GetData(), bVisible, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	// The key belongs to whoever runs the spec, so an unset snapshot has to leave it absent rather than written false.
	void RestorePersistedDetailsPanelState(const TOptional<bool>& Snapshot)
	{
		if (Snapshot.IsSet())
		{
			WritePersistedDetailsPanelState(Snapshot.GetValue());
			return;
		}

		ClearPersistedDetailsPanelState();
	}

	constexpr FStringView WindowConfigSection = TEXTVIEW("ModularTestRunnerWindow");
	constexpr FStringView RunCountConfigKey = TEXTVIEW("RunConfigRunCount");

	void ClearPersistedRunCount()
	{
		GConfig->RemoveKey(WindowConfigSection.GetData(), RunCountConfigKey.GetData(), GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	// Unset separates a key the dialog never wrote from one it wrote as a value.
	TOptional<int32> ReadPersistedRunCount()
	{
		int32 Persisted = 0;
		if (GConfig->GetInt(WindowConfigSection.GetData(), RunCountConfigKey.GetData(), Persisted, GEditorPerProjectIni))
		{
			return Persisted;
		}

		return TOptional<int32>();
	}

	void WritePersistedRunCount(int32 RunCount)
	{
		GConfig->SetInt(WindowConfigSection.GetData(), RunCountConfigKey.GetData(), RunCount, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	// The key belongs to whoever runs the spec, so an unset snapshot has to leave it absent rather than written zero.
	void RestorePersistedRunCount(const TOptional<int32>& Snapshot)
	{
		if (Snapshot.IsSet())
		{
			WritePersistedRunCount(Snapshot.GetValue());
			return;
		}

		ClearPersistedRunCount();
	}

	constexpr FStringView SelectedBackendConfigKey = TEXTVIEW("SelectedBackend");

	// Initialize applies a persisted backend to the process-wide override, so an It that calls it snapshots, clears, and restores this key.
	TOptional<FString> ReadPersistedBackend()
	{
		FString Persisted;
		if (GConfig->GetString(WindowConfigSection.GetData(), SelectedBackendConfigKey.GetData(), Persisted, GEditorPerProjectIni))
		{
			return Persisted;
		}

		return TOptional<FString>();
	}

	void ClearPersistedBackend()
	{
		GConfig->RemoveKey(WindowConfigSection.GetData(), SelectedBackendConfigKey.GetData(), GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	void RestorePersistedBackend(const TOptional<FString>& Snapshot)
	{
		if (Snapshot.IsSet())
		{
			GConfig->SetString(WindowConfigSection.GetData(), SelectedBackendConfigKey.GetData(), *Snapshot.GetValue(), GEditorPerProjectIni);
			GConfig->Flush(false, GEditorPerProjectIni);

			return;
		}

		ClearPersistedBackend();
	}

	TSharedPtr<SModularTestRunConfigDialog> FindRunConfigDialog(const SModularTestRunnerWindow& Window)
	{
		const TSharedPtr<SWindow> DialogWindow = FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(Window);
		if (!DialogWindow.IsValid())
		{
			return nullptr;
		}

		return StaticCastSharedPtr<SModularTestRunConfigDialog>(FindDescendantWidget(DialogWindow.ToSharedRef(), TEXT("SModularTestRunConfigDialog")));
	}

	TSharedPtr<SSpinBox<int32>> FindRunCountSpinBox(const SModularTestRunnerWindow& Window)
	{
		const TSharedPtr<SModularTestRunConfigDialog> Dialog = FindRunConfigDialog(Window);
		if (!Dialog.IsValid())
		{
			return nullptr;
		}

		return StaticCastSharedPtr<SSpinBox<int32>>(FindDescendantWidget(Dialog.ToSharedRef(), TEXT("SSpinBox<int32>")));
	}

	// Closed here so the popup goes with the It, not with the runner destructor, which runs whenever the last widget reference drops.
	void DestroyRunConfigDialog(const SModularTestRunnerWindow& Window)
	{
		const TSharedPtr<SWindow> DialogWindow = FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(Window);
		if (DialogWindow.IsValid())
		{
			FSlateApplication::Get().DestroyWindowImmediately(DialogWindow.ToSharedRef());
		}
	}

	TSharedPtr<SExpandableArea> FindAdvancedArea(const SModularTestRunnerWindow& Window)
	{
		const TSharedPtr<SModularTestRunConfigDialog> Dialog = FindRunConfigDialog(Window);
		if (!Dialog.IsValid())
		{
			return nullptr;
		}

		return StaticCastSharedPtr<SExpandableArea>(FindDescendantWidget(Dialog.ToSharedRef(), TEXT("SExpandableArea")));
	}

	bool HasBackendControl(const TSharedRef<SWidget>& Root)
	{
		return FindDescendantWidget(Root, TEXT("SSegmentedControl<EMTFBackend>")).IsValid();
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

EMTFTestContext UModularTestRunnerUIServerOnlyTest::GetRequiredContext_Implementation() const
{
	return EMTFTestContext::Server;
}

EMTFTestContext UModularTestRunnerUIServerOnlySuite::GetSupportedContexts_Implementation() const
{
	return EMTFTestContext::Server;
}

TSubclassOf<UModularTestSuite> UModularTestRunnerUIWidgetSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUIWidgetSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("SModularTestRunnerWindow"), [this]()
	{
		It(TEXT("Widget_HostProbe_PumpAndReadback"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized in the editor-context MTF host"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			// An unchecked leaf keeps the run-count label at zero while still giving the root filter-visible content.
			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Leaf->SetChecked(false);
			Suite->AddChild(Leaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);

			const TSharedRef<SWindow> HostWindow = SNew(SWindow)
				.ClientSize(FVector2D(800.0, 600.0))
				[
					Runner
				];

			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			const FText CheckedCount = FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner);
			TEST_ASSERT_EQUAL_STRING(TEXT("The hosted run-count handler reads zero when no test is checked"), CheckedCount.ToString(), TEXT("0"));

			const TArray<FTestItemPtr>& Roots = ViewModel->GetRootItems();
			TEST_REQUIRE_TRUE(TEXT("Refresh populated at least one registry root"), Roots.Num() > 0);

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::GetEmpty());
			FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Roots[0]);

			TEST_ASSERT_TRUE(TEXT("Selection round-trips through the hosted window"), FModularTestRunnerWindowTestAccessor::GetSelectedItem(*Runner) == Roots[0]);
			TEST_ASSERT_TRUE(TEXT("The empty filter leaves at least one visible root"), FModularTestRunnerWindowTestAccessor::GetFilteredRootItems(*Runner).Num() > 0);
		});
	});

	Describe(TEXT("SetCheckStateForAllItems"), [this]()
	{
		It(TEXT("Widget_UncheckAllZeroesHiddenRows"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> VisibleLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			const TSharedPtr<FTestCaseItem> HiddenLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			Suite->AddChild(VisibleLeaf);
			Suite->AddChild(HiddenLeaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_TRUE(TEXT("Both run-by-default leaves start checked"), VisibleLeaf->IsChecked() && HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::FromString(TEXT("Smoke")));
			TEST_ASSERT_TRUE(TEXT("The smoke leaf passes the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, VisibleLeaf));
			TEST_ASSERT_FALSE(TEXT("The other leaf is hidden by the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, HiddenLeaf));
			TEST_ASSERT_TRUE(TEXT("The filter-hidden leaf is still checked before the uncheck"), HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::SetCheckStateForAllItems(*Runner, false);
			TEST_ASSERT_FALSE(TEXT("Uncheck all clears the filter-visible leaf"), VisibleLeaf->IsChecked());
			TEST_ASSERT_FALSE(TEXT("Uncheck all reaches the filter-hidden leaf too"), HiddenLeaf->IsChecked());
		});

		It(TEXT("Widget_CheckAllArmsOnlyFilterVisibleRows"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> VisibleLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			const TSharedPtr<FTestCaseItem> HiddenLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			Suite->AddChild(VisibleLeaf);
			Suite->AddChild(HiddenLeaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::SetCheckStateForAllItems(*Runner, false);
			TEST_ASSERT_TRUE(TEXT("Both leaves start unchecked before the filtered check-all"), !VisibleLeaf->IsChecked() && !HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::FromString(TEXT("Smoke")));
			TEST_ASSERT_TRUE(TEXT("The smoke leaf passes the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, VisibleLeaf));
			TEST_ASSERT_FALSE(TEXT("The other leaf is hidden by the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, HiddenLeaf));

			FModularTestRunnerWindowTestAccessor::SetCheckStateForAllItems(*Runner, true);
			TEST_ASSERT_TRUE(TEXT("Check all arms the filter-visible leaf"), VisibleLeaf->IsChecked());
			TEST_ASSERT_FALSE(TEXT("Check all leaves the filter-hidden leaf unarmed"), HiddenLeaf->IsChecked());
		});
	});

	Describe(TEXT("AllItemsCheckbox"), [this]()
	{
		It(TEXT("Widget_AllItemsStateReflectsFilteredAggregate"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			// The all-items state folds every root, so the filter names the discovery-excluded fixture leaf: no live registry row can share that name and join the fold.
			const TSharedPtr<FTestCaseItem> VisibleLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			const TSharedPtr<FTestCaseItem> HiddenLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(VisibleLeaf);
			Suite->AddChild(HiddenLeaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_TRUE(TEXT("Both run-by-default leaves start checked"), VisibleLeaf->IsChecked() && HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::FromString(TEXT("FilterLeaf")));
			TEST_REQUIRE_TRUE(TEXT("The fixture leaf passes the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, VisibleLeaf));
			TEST_REQUIRE_FALSE(TEXT("The other leaf is hidden by the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, HiddenLeaf));

			TEST_ASSERT_TRUE(TEXT("A uniformly checked filter scope reads checked"), FModularTestRunnerWindowTestAccessor::GetAllItemsCheckState(*Runner) == ECheckBoxState::Checked);

			VisibleLeaf->SetChecked(false);
			TEST_ASSERT_TRUE(TEXT("Unchecking the only filter-visible leaf reads unchecked, leaving the still-checked hidden leaf out of the fold"), FModularTestRunnerWindowTestAccessor::GetAllItemsCheckState(*Runner) == ECheckBoxState::Unchecked);
			TEST_ASSERT_TRUE(TEXT("The filter-hidden leaf stays checked while the all-items checkbox reads unchecked"), HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::GetEmpty());
			TEST_ASSERT_TRUE(TEXT("Clearing the filter folds both leaves and reads undetermined"), FModularTestRunnerWindowTestAccessor::GetAllItemsCheckState(*Runner) == ECheckBoxState::Undetermined);
		});

		It(TEXT("Widget_AllItemsCheckArmsOnlyFilterVisibleRows"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> VisibleLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			const TSharedPtr<FTestCaseItem> HiddenLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(VisibleLeaf);
			Suite->AddChild(HiddenLeaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::SetCheckStateForAllItems(*Runner, false);
			TEST_ASSERT_TRUE(TEXT("Both leaves start unchecked before the all-items check"), !VisibleLeaf->IsChecked() && !HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::FromString(TEXT("FilterLeaf")));
			TEST_REQUIRE_TRUE(TEXT("The fixture leaf passes the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, VisibleLeaf));
			TEST_REQUIRE_FALSE(TEXT("The other leaf is hidden by the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, HiddenLeaf));

			FModularTestRunnerWindowTestAccessor::OnAllItemsCheckStateChanged(*Runner, ECheckBoxState::Checked);
			TEST_ASSERT_TRUE(TEXT("The all-items check arms the filter-visible leaf"), VisibleLeaf->IsChecked());
			TEST_ASSERT_FALSE(TEXT("The all-items check leaves the filter-hidden leaf unarmed"), HiddenLeaf->IsChecked());
		});

		It(TEXT("Widget_AllItemsUncheckClearsHiddenRowsToo"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> VisibleLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			const TSharedPtr<FTestCaseItem> HiddenLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(VisibleLeaf);
			Suite->AddChild(HiddenLeaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_TRUE(TEXT("Both run-by-default leaves start checked"), VisibleLeaf->IsChecked() && HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::FromString(TEXT("FilterLeaf")));
			TEST_REQUIRE_TRUE(TEXT("The fixture leaf passes the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, VisibleLeaf));
			TEST_REQUIRE_FALSE(TEXT("The other leaf is hidden by the active filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, HiddenLeaf));
			TEST_ASSERT_TRUE(TEXT("The filter-hidden leaf is still checked before the all-items uncheck"), HiddenLeaf->IsChecked());

			FModularTestRunnerWindowTestAccessor::OnAllItemsCheckStateChanged(*Runner, ECheckBoxState::Unchecked);
			TEST_ASSERT_FALSE(TEXT("The all-items uncheck clears the filter-visible leaf"), VisibleLeaf->IsChecked());
			TEST_ASSERT_FALSE(TEXT("The all-items uncheck reaches the filter-hidden leaf too"), HiddenLeaf->IsChecked());
		});

		It(TEXT("Widget_AllItemsPartialClickArmsEveryVisibleRow"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> CheckedLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			const TSharedPtr<FTestCaseItem> UncheckedLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());

			UncheckedLeaf->SetChecked(false);

			Suite->AddChild(CheckedLeaf);
			Suite->AddChild(UncheckedLeaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			// An empty filter still has to be applied: the check dispatch reads the visibility map, which starts unbuilt.
			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::GetEmpty());

			const TSharedPtr<SCheckBox> HeaderCheckbox = FindHeaderCheckbox(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The tree header hosts an all-items checkbox"), HeaderCheckbox.IsValid());

			HeaderCheckbox->SlatePrepass();

			TEST_REQUIRE_TRUE(TEXT("The mixed tree renders the all-items checkbox partially checked"), HeaderCheckbox->GetCheckedState() == ECheckBoxState::Undetermined);

			HeaderCheckbox->ToggleCheckedState();

			TEST_ASSERT_TRUE(TEXT("Clicking a partial all-items checkbox arms the already-checked leaf instead of clearing it"), CheckedLeaf->IsChecked());
			TEST_ASSERT_TRUE(TEXT("Clicking a partial all-items checkbox arms the unchecked leaf"), UncheckedLeaf->IsChecked());
		});

		It(TEXT("Widget_AllItemsDisablesWhenFilterHidesEveryCheckableRow"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> VisibleLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			const TSharedPtr<FTestCaseItem> HiddenLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(VisibleLeaf);
			Suite->AddChild(HiddenLeaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::FromString(TEXT("FilterLeaf")));
			const TOptional<bool> EnabledWithMatch = GetHeaderCheckboxEnabled(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The tree header hosts an all-items checkbox"), EnabledWithMatch.IsSet());
			TEST_ASSERT_TRUE(TEXT("A filter that still shows a checkable row leaves the all-items checkbox enabled"), EnabledWithMatch.GetValue());

			FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::FromString(TEXT("ZzzMatchesNoRow")));
			TEST_ASSERT_FALSE(TEXT("The fixture leaf no longer passes the filter"), FModularTestRunnerWindowTestAccessor::DoesItemPassFilter(*Runner, VisibleLeaf));
			TEST_ASSERT_TRUE(TEXT("The filtered-out rows stay checked, so the tree still holds checkable content"), VisibleLeaf->IsChecked() && HiddenLeaf->IsChecked());

			const TOptional<bool> EnabledWithoutMatch = GetHeaderCheckboxEnabled(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The tree header still hosts an all-items checkbox"), EnabledWithoutMatch.IsSet());
			TEST_ASSERT_FALSE(TEXT("A filter that hides every checkable row disables the all-items checkbox rather than leaving an inert one"), EnabledWithoutMatch.GetValue());

			TEST_ASSERT_TRUE(TEXT("An empty filter scope reads unchecked"), FModularTestRunnerWindowTestAccessor::GetAllItemsCheckState(*Runner) == ECheckBoxState::Unchecked);
		});

		It(TEXT("Widget_AllItemsFoldIgnoresContextExcludedLeaf"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> ApplicableLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			const TSharedPtr<FTestCaseItem> ExcludedLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIServerOnlyTest>());
			Suite->AddChild(ApplicableLeaf);
			Suite->AddChild(ExcludedLeaf);

			TEST_REQUIRE_TRUE(TEXT("The smoke leaf is context-applicable and armed in the editor host"), ApplicableLeaf->IsValid() && ApplicableLeaf->IsChecked());
			TEST_REQUIRE_FALSE(TEXT("The server-only leaf is context-excluded in the editor host"), ExcludedLeaf->IsValid());
			TEST_REQUIRE_TRUE(TEXT("The context-excluded leaf is still born checked, so only its validity can keep it out of the fold"), ExcludedLeaf->IsChecked());

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_REQUIRE_TRUE(TEXT("No filter has been built, so the excluded leaf sits inside the fold's visibility scope and only its validity can keep it out"), FModularTestRunnerWindowTestAccessor::GetFilteredRootItems(*Runner).IsEmpty());

			TEST_ASSERT_TRUE(TEXT("An unfiltered fold reads checked, leaving the context-excluded leaf out of the aggregate"), FModularTestRunnerWindowTestAccessor::GetAllItemsCheckState(*Runner) == ECheckBoxState::Checked);

			// Both leaves checked reads checked either way; only a diverging excluded leaf can prove the fold gates on validity.
			ExcludedLeaf->SetChecked(false);
			TEST_REQUIRE_FALSE(TEXT("The context-excluded leaf takes the uncheck"), ExcludedLeaf->IsChecked());

			TEST_ASSERT_TRUE(TEXT("An excluded leaf whose state diverges from the fold still stays out of it"), FModularTestRunnerWindowTestAccessor::GetAllItemsCheckState(*Runner) == ECheckBoxState::Checked);
		});
	});

	Describe(TEXT("OnGenerateRow"), [this]()
	{
		It(TEXT("Widget_UnmountedAndMountFailedRowsDisableCheckbox"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);
			const TSharedPtr<FPluginItem> MountFailedPlugin = MakePlugin(TEXT("MountFailedPlugin"), EPluginMountState::MountFailed);
			const TSharedPtr<FPluginItem> UnmountingPlugin = MakePlugin(TEXT("UnmountingPlugin"), EPluginMountState::Unmounting);
			const TSharedPtr<FPluginItem> UnmountFailedPlugin = MakePlugin(TEXT("UnmountFailedPlugin"), EPluginMountState::UnmountFailed);

			const TSharedPtr<FPluginItem> MountedPlugin = MakePlugin(TEXT("MountedPlugin"), EPluginMountState::Mounted);
			MountedPlugin->AddChild(MakeSuiteItem());

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			const TOptional<bool> UnmountedEnabled = GetRowCheckboxEnabled(*Runner, UnmountedPlugin);
			TEST_REQUIRE_TRUE(TEXT("The unmounted plugin row has a checkbox"), UnmountedEnabled.IsSet());
			TEST_ASSERT_FALSE(TEXT("An unmounted plugin row renders a disabled checkbox"), UnmountedEnabled.GetValue());

			const TOptional<bool> MountFailedEnabled = GetRowCheckboxEnabled(*Runner, MountFailedPlugin);
			TEST_REQUIRE_TRUE(TEXT("The mount-failed plugin row has a checkbox"), MountFailedEnabled.IsSet());
			TEST_ASSERT_FALSE(TEXT("A mount-failed plugin row renders a disabled checkbox"), MountFailedEnabled.GetValue());

			const TOptional<bool> UnmountingEnabled = GetRowCheckboxEnabled(*Runner, UnmountingPlugin);
			TEST_REQUIRE_TRUE(TEXT("The unmounting plugin row has a checkbox"), UnmountingEnabled.IsSet());
			TEST_ASSERT_FALSE(TEXT("A transitional unmounting plugin row renders a disabled checkbox"), UnmountingEnabled.GetValue());

			const TOptional<bool> UnmountFailedEnabled = GetRowCheckboxEnabled(*Runner, UnmountFailedPlugin);
			TEST_REQUIRE_TRUE(TEXT("The unmount-failed plugin row has a checkbox"), UnmountFailedEnabled.IsSet());
			TEST_ASSERT_FALSE(TEXT("An unmount-failed plugin row renders a disabled checkbox"), UnmountFailedEnabled.GetValue());

			const TOptional<bool> MountedEnabled = GetRowCheckboxEnabled(*Runner, MountedPlugin);
			TEST_REQUIRE_TRUE(TEXT("The mounted plugin row has a checkbox"), MountedEnabled.IsSet());
			TEST_ASSERT_TRUE(TEXT("A mounted plugin with tests renders an enabled checkbox"), MountedEnabled.GetValue());
		});
	});

	Describe(TEXT("ContextExclusionRendering"), [this]()
	{
		It(TEXT("Widget_ContextExcludedCheckedRowRendersDisabled"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			// A Server-required test under the Editor fixture suite cannot run in the editor host, yet arms run-by-default.
			const TSharedPtr<FTestCaseItem> ExcludedLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIServerOnlyTest>());
			const TSharedPtr<FTestCaseItem> ApplicableLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());

			TEST_REQUIRE_TRUE(TEXT("The server-only leaf is context-excluded in the editor host"), !ExcludedLeaf->IsValid());
			TEST_REQUIRE_TRUE(TEXT("The smoke leaf is context-applicable in the editor host"), ApplicableLeaf->IsValid());
			TEST_ASSERT_TRUE(TEXT("The context-excluded leaf still arms by default, so its row is checked-but-excluded"), ExcludedLeaf->IsChecked());

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_FALSE(TEXT("A context-excluded checked leaf renders a disabled row"), GetRowEnabled(*Runner, ExcludedLeaf));
			TEST_ASSERT_TRUE(TEXT("A context-applicable checked leaf renders an enabled row"), GetRowEnabled(*Runner, ApplicableLeaf));
		});

		It(TEXT("SuiteRow_ContextSupportGatesSuiteValidity"), [this]()
		{
			// Suite header rows have no per-test required context; they grey purely on whether their supported set overlaps this process.
			const TSharedPtr<FSuiteItem> ServerOnlySuite = MakeShared<FSuiteItem>(TEXT("Plugin"), GetDefault<UModularTestRunnerUIServerOnlySuite>());
			const TSharedPtr<FSuiteItem> EditorSuite = MakeShared<FSuiteItem>(TEXT("Plugin"), GetDefault<UModularTestRunnerUISuite>());

			TEST_ASSERT_FALSE(TEXT("A Server-only suite row reads invalid in the editor host"), ServerOnlySuite->IsValid());
			TEST_ASSERT_TRUE(TEXT("An Editor-supporting suite row reads valid in the editor host"), EditorSuite->IsValid());
		});
	});

	Describe(TEXT("OnGetCheckedTestsCount"), [this]()
	{
		It(TEXT("Widget_RunCountLabelTracksCheckedState"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(Leaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_EQUAL_STRING(TEXT("The count label counts the checked test only"), FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner).ToString(), TEXT("1"));

			Leaf->SetChecked(false);
			TEST_ASSERT_EQUAL_STRING(TEXT("Unchecking the only test zeroes the count label"), FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner).ToString(), TEXT("0"));

			Leaf->SetChecked(true);
			TEST_ASSERT_EQUAL_STRING(TEXT("Re-checking the test restores the count label"), FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner).ToString(), TEXT("1"));
		});
	});

	Describe(TEXT("OnSelectionChanged"), [this]()
	{
		It(TEXT("Widget_SelectionPopulatesDetailsAndLogList"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("selection log entry"), EAutomationEventType::Info });

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Leaf);

			TEST_ASSERT_TRUE(TEXT("Selection records the selected item"), FModularTestRunnerWindowTestAccessor::GetSelectedItem(*Runner) == Leaf);

			const TArray<TSharedRef<FTestLogMessage>>& Logs = FModularTestRunnerWindowTestAccessor::GetMessageLogs(*Runner);
			TEST_REQUIRE_EQUAL_INT(TEXT("Selection populates the log list with the item's messages"), Logs.Num(), 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("The populated log line is the selected item's message"), Logs[0]->Text, TEXT("selection log entry"));

			UObject* Details = FModularTestRunnerWindowTestAccessor::GetSelectedDetailsObject(*Runner);
			TEST_REQUIRE_TRUE(TEXT("Selection populates the details panel"), Details != nullptr);
			TEST_ASSERT_TRUE(TEXT("The details object matches the selected item type"), Details->IsA<UTestCaseDetailsObject>());
		});
	});

	Describe(TEXT("DetailsPanelToggle"), [this]()
	{
		It(TEXT("Widget_DetailsPanelHiddenByDefaultAndToggles"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TOptional<bool> SavedDetailsPanelState = ReadPersistedDetailsPanelState();
			ClearPersistedDetailsPanelState();
			ON_SCOPE_EXIT
			{
				RestorePersistedDetailsPanelState(SavedDetailsPanelState);
			};

			// The window has to be built after the clear so Construct reads the cleared config rather than a state this It never set.
			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_FALSE(TEXT("The details panel starts hidden"), FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(*Runner));

			FModularTestRunnerWindowTestAccessor::ToggleDetailsPanel(*Runner);
			TEST_ASSERT_TRUE(TEXT("Toggling shows the details panel"), FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(*Runner));

			const TOptional<bool> PersistedWhenShown = ReadPersistedDetailsPanelState();
			TEST_REQUIRE_TRUE(TEXT("Showing the panel writes the editor config"), PersistedWhenShown.IsSet());
			TEST_ASSERT_TRUE(TEXT("The persisted state matches the shown panel"), PersistedWhenShown.GetValue());

			FModularTestRunnerWindowTestAccessor::ToggleDetailsPanel(*Runner);
			TEST_ASSERT_FALSE(TEXT("Toggling again hides it"), FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(*Runner));

			const TOptional<bool> PersistedWhenHidden = ReadPersistedDetailsPanelState();
			TEST_REQUIRE_TRUE(TEXT("Hiding the panel writes the editor config too"), PersistedWhenHidden.IsSet());
			TEST_ASSERT_FALSE(TEXT("The persisted state matches the hidden panel"), PersistedWhenHidden.GetValue());
		});

		It(TEXT("Widget_DetailsPanelPopulatesWhileHidden"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TOptional<bool> SavedDetailsPanelState = ReadPersistedDetailsPanelState();
			ClearPersistedDetailsPanelState();
			ON_SCOPE_EXIT
			{
				RestorePersistedDetailsPanelState(SavedDetailsPanelState);
			};

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_REQUIRE_FALSE(TEXT("The details panel is hidden before the selection"), FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(*Runner));

			FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Leaf);

			// A hidden panel still tracks the selection, so opening it later shows the current row instead of an empty view.
			UObject* Details = FModularTestRunnerWindowTestAccessor::GetSelectedDetailsObject(*Runner);
			TEST_REQUIRE_TRUE(TEXT("Selection populates the details panel while it is hidden"), Details != nullptr);
			TEST_ASSERT_TRUE(TEXT("The details object matches the selected item type"), Details->IsA<UTestCaseDetailsObject>());
			TEST_ASSERT_FALSE(TEXT("Populating the hidden panel never opens it"), FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(*Runner));
		});

		It(TEXT("Widget_DetailsPanelRestoresPersistedVisibleState"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TOptional<bool> SavedDetailsPanelState = ReadPersistedDetailsPanelState();
			WritePersistedDetailsPanelState(true);
			ON_SCOPE_EXIT
			{
				RestorePersistedDetailsPanelState(SavedDetailsPanelState);
			};

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_REQUIRE_TRUE(TEXT("A persisted shown state loads the panel visible"), FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(*Runner));
			TEST_ASSERT_TRUE(TEXT("The loaded state maps the details slot to visible"), FModularTestRunnerWindowTestAccessor::GetDetailsPanelVisibility(*Runner) == EVisibility::Visible);

			const TSharedPtr<SCheckBox> ToggleCheckbox = FModularTestRunnerWindowTestAccessor::GetDetailsToggleCheckbox(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The toolbar hosts a details toggle"), ToggleCheckbox.IsValid());

			ToggleCheckbox->SlatePrepass();
			TEST_ASSERT_TRUE(TEXT("The toolbar toggle renders checked while the panel is shown"), ToggleCheckbox->GetCheckedState() == ECheckBoxState::Checked);

			ToggleCheckbox->ToggleCheckedState();

			TEST_ASSERT_FALSE(TEXT("Clicking the real toolbar toggle hides the panel"), FModularTestRunnerWindowTestAccessor::IsDetailsPanelVisible(*Runner));
			TEST_ASSERT_TRUE(TEXT("Hiding the panel maps the details slot to collapsed"), FModularTestRunnerWindowTestAccessor::GetDetailsPanelVisibility(*Runner) == EVisibility::Collapsed);
		});
	});

	Describe(TEXT("OnContextMenuOpening"), [this]()
	{
		It(TEXT("Widget_ContextMenuContentsPerRowTypeAndMountState"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedPtr<FPluginItem> MountedPlugin = MakePlugin(TEXT("MountedPlugin"), EPluginMountState::Mounted);
			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);
			const TSharedPtr<FPluginItem> UnmountingPlugin = MakePlugin(TEXT("UnmountingPlugin"), EPluginMountState::Unmounting);
			const TSharedPtr<FPluginItem> UnmountFailedPlugin = MakePlugin(TEXT("UnmountFailedPlugin"), EPluginMountState::UnmountFailed);
			const TSharedPtr<FSuiteItem> Suite = MakeSuiteItem();
			const TSharedPtr<FTestCaseItem> Test = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			const TArray<FString> MountedLabels = CollectContextMenuEntryLabels(*Runner, MountedPlugin);
			TEST_ASSERT_TRUE(TEXT("A mounted plugin offers Unmount and Copy Name, not Mount"), MountedLabels.Contains(TEXT("Unmount")) && MountedLabels.Contains(TEXT("Copy Name")) && !MountedLabels.Contains(TEXT("Mount")));

			const TArray<FString> UnmountedLabels = CollectContextMenuEntryLabels(*Runner, UnmountedPlugin);
			TEST_ASSERT_TRUE(TEXT("An unmounted plugin offers Mount and Copy Name, not Unmount"), UnmountedLabels.Contains(TEXT("Mount")) && UnmountedLabels.Contains(TEXT("Copy Name")) && !UnmountedLabels.Contains(TEXT("Unmount")));

			const TArray<FString> UnmountingLabels = CollectContextMenuEntryLabels(*Runner, UnmountingPlugin);
			TEST_ASSERT_TRUE(TEXT("A transitional unmounting plugin offers Copy Name but neither Mount nor Unmount"), UnmountingLabels.Contains(TEXT("Copy Name")) && !UnmountingLabels.Contains(TEXT("Mount")) && !UnmountingLabels.Contains(TEXT("Unmount")));

			const TArray<FString> UnmountFailedLabels = CollectContextMenuEntryLabels(*Runner, UnmountFailedPlugin);
			TEST_ASSERT_TRUE(TEXT("An unmount-failed plugin offers Mount to retry and Copy Name, not Unmount"), UnmountFailedLabels.Contains(TEXT("Mount")) && UnmountFailedLabels.Contains(TEXT("Copy Name")) && !UnmountFailedLabels.Contains(TEXT("Unmount")));

			const TArray<FString> SuiteLabels = CollectContextMenuEntryLabels(*Runner, Suite);
			TEST_ASSERT_TRUE(TEXT("A suite offers Copy Name and Open in IDE, no mount action"), SuiteLabels.Contains(TEXT("Copy Name")) && SuiteLabels.Contains(TEXT("Open in IDE")) && !SuiteLabels.Contains(TEXT("Mount")) && !SuiteLabels.Contains(TEXT("Unmount")));

			const TArray<FString> TestLabels = CollectContextMenuEntryLabels(*Runner, Test);
			TEST_ASSERT_TRUE(TEXT("A test offers Copy Name, its CLI Copy command and Open in IDE"), TestLabels.Contains(TEXT("Copy Name")) && TestLabels.Contains(TEXT("Copy command")) && TestLabels.Contains(TEXT("Open in IDE")));
		});
	});

	Describe(TEXT("OnLogContextMenuOpening"), [this]()
	{
		It(TEXT("Widget_SelectedLogRowsOfferCopy"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("first result line"), EAutomationEventType::Info });
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("second result line"), EAutomationEventType::Info });

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Leaf);

			const TArray<TSharedRef<FTestLogMessage>>& Logs = FModularTestRunnerWindowTestAccessor::GetMessageLogs(*Runner);
			TEST_REQUIRE_EQUAL_INT(TEXT("Selection populates the log list with the item's messages"), Logs.Num(), 2);

			const TArray<FString> Labels = CollectLogContextMenuEntryLabels(*Runner, Logs[0]);
			TEST_ASSERT_TRUE(TEXT("A selected log row offers Copy"), Labels.Num() == 1 && Labels.Contains(TEXT("Copy")));
		});
	});

	Describe(TEXT("CopySelectedLogMessages"), [this]()
	{
		It(TEXT("Widget_CopySelectedLogRows_RoundTripsClipboard"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			// Snapshot and restore the user's real clipboard; the round-trip below overwrites it.
			FString SavedClipboard;
			FPlatformApplicationMisc::ClipboardPaste(SavedClipboard);
			ON_SCOPE_EXIT
			{
				FPlatformApplicationMisc::ClipboardCopy(*SavedClipboard);
			};

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("first result line"), EAutomationEventType::Info });
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("second result line"), EAutomationEventType::Info });
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("third result line"), EAutomationEventType::Info });
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("fourth result line"), EAutomationEventType::Info });

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Leaf);

			const TArray<TSharedRef<FTestLogMessage>>& Logs = FModularTestRunnerWindowTestAccessor::GetMessageLogs(*Runner);
			TEST_REQUIRE_EQUAL_INT(TEXT("Selection populates the log list with the item's messages"), Logs.Num(), 4);

			FModularTestRunnerWindowTestAccessor::SetLogSelection(*Runner, Logs[3]);
			FModularTestRunnerWindowTestAccessor::SetLogSelection(*Runner, Logs[2]);
			FModularTestRunnerWindowTestAccessor::SetLogSelection(*Runner, Logs[0]);

			if (!TryWriteClipboardMarker(FGuid::NewGuid().ToString()))
			{
				AddWarning(TEXT("the clipboard could not be reserved: another process holds or clears it"));
				return;
			}

			FModularTestRunnerWindowTestAccessor::CopySelectedLogMessages(*Runner);

			FString Pasted;
			if (!TryReadClipboardText(Pasted))
			{
				AddWarning(TEXT("the clipboard could not be read back: another process holds or clears it"));
				return;
			}

			const FString Expected = Logs[0]->Text + LINE_TERMINATOR + Logs[2]->Text + LINE_TERMINATOR + Logs[3]->Text;
			TEST_ASSERT_EQUAL_STRING(TEXT("Bottom-up subset selection copies in on-screen order, not click order"), Pasted, Expected);
		});
	});

	Describe(TEXT("OnLogListKeyDown"), [this]()
	{
		It(TEXT("Widget_LogListCtrlC_RoutesToCopy"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			// Snapshot and restore the user's real clipboard; the Ctrl+C path below overwrites it.
			FString SavedClipboard;
			FPlatformApplicationMisc::ClipboardPaste(SavedClipboard);
			ON_SCOPE_EXIT
			{
				FPlatformApplicationMisc::ClipboardCopy(*SavedClipboard);
			};

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Leaf->AddMessageLog(FTestLogMessage{ TEXT("ctrl-c result line"), EAutomationEventType::Info });

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Leaf);

			const TArray<TSharedRef<FTestLogMessage>>& Logs = FModularTestRunnerWindowTestAccessor::GetMessageLogs(*Runner);
			TEST_REQUIRE_EQUAL_INT(TEXT("Selection populates the log list with the item's message"), Logs.Num(), 1);
			FModularTestRunnerWindowTestAccessor::SetLogSelection(*Runner, Logs[0]);

			if (!TryWriteClipboardMarker(FGuid::NewGuid().ToString()))
			{
				AddWarning(TEXT("the clipboard could not be reserved: another process holds or clears it"));
				return;
			}

			const FKeyEvent CtrlC(EKeys::C, FModifierKeysState(false, false, true, false, false, false, false, false, false), 0, false, 0, 0);
			const FReply CtrlCReply = FModularTestRunnerWindowTestAccessor::OnLogListKeyDown(*Runner, CtrlC);
			TEST_ASSERT_TRUE(TEXT("Ctrl+C over the log list is handled"), CtrlCReply.IsEventHandled());

			FString PastedAfterCtrlC;
			if (!TryReadClipboardText(PastedAfterCtrlC))
			{
				AddWarning(TEXT("the clipboard could not be read back: another process holds or clears it"));
				return;
			}
			TEST_ASSERT_EQUAL_STRING(TEXT("Ctrl+C routes to copy and writes the selected row"), PastedAfterCtrlC, Logs[0]->Text);

			const FString Sentinel = FGuid::NewGuid().ToString();
			if (!TryWriteClipboardMarker(Sentinel))
			{
				AddWarning(TEXT("the clipboard could not be reserved: another process holds or clears it"));
				return;
			}

			const FKeyEvent PlainC(EKeys::C, FModifierKeysState(), 0, false, 0, 0);
			const FReply PlainCReply = FModularTestRunnerWindowTestAccessor::OnLogListKeyDown(*Runner, PlainC);
			TEST_ASSERT_FALSE(TEXT("Plain C without control is not handled"), PlainCReply.IsEventHandled());

			FString PastedAfterPlainC;
			if (!TryReadClipboardText(PastedAfterPlainC))
			{
				AddWarning(TEXT("the clipboard could not be read back: another process holds or clears it"));
				return;
			}
			TEST_ASSERT_EQUAL_STRING(TEXT("Plain C leaves the clipboard unchanged"), PastedAfterPlainC, Sentinel);
		});
	});

	Describe(TEXT("OnDataChanged"), [this]()
	{
		It(TEXT("Widget_LogPanelAppendsOnDataChange"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(Leaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Leaf);
			const int32 LogCountBefore = FModularTestRunnerWindowTestAccessor::GetMessageLogs(*Runner).Num();

			Leaf->AddMessageLog(FTestLogMessage{ TEXT("appended on data change"), EAutomationEventType::Info });
			ViewModel->OnDataChanged.Broadcast();

			const TArray<TSharedRef<FTestLogMessage>>& Logs = FModularTestRunnerWindowTestAccessor::GetMessageLogs(*Runner);
			TEST_ASSERT_EQUAL_INT(TEXT("The log list grows by the appended message on data change"), Logs.Num(), LogCountBefore + 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("The appended message is the newest log line"), Logs.Last()->Text, TEXT("appended on data change"));
		});
	});

	Describe(TEXT("RunButtonMountMode"), [this]()
	{
		It(TEXT("Widget_MountButtonLabelReadsMountForMountableSelection"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::SetTreeSelection(*Runner, UnmountedPlugin);

			TEST_ASSERT_EQUAL_STRING(TEXT("A mountable selection morphs the button label"), FModularTestRunnerWindowTestAccessor::GetRunButtonLabel(*Runner).ToString(), TEXT("Mount (1)"));
		});

		It(TEXT("Widget_MountButtonLabelReadsRunCountOtherwise"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			const TSharedPtr<FTestCaseItem> Leaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(Leaf);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_EQUAL_STRING(TEXT("No mountable selection keeps the bare run count"), FModularTestRunnerWindowTestAccessor::GetRunButtonLabel(*Runner).ToString(), TEXT("1"));
		});

		It(TEXT("Widget_RunButtonIconTintTracksTheButtonMode"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_ASSERT_TRUE(TEXT("An idle run-mode button tints its play icon green"), FModularTestRunnerWindowTestAccessor::GetRunAutomationIconColor(*Runner) == FStyleColors::AccentGreen);

			FModularTestRunnerWindowTestAccessor::SetViewModelRunning(*Runner, true);
			TEST_ASSERT_TRUE(TEXT("A live run tints the stop icon red"), FModularTestRunnerWindowTestAccessor::GetRunAutomationIconColor(*Runner) == FStyleColors::AccentRed);

			FModularTestRunnerWindowTestAccessor::SetViewModelRunning(*Runner, false);
			FModularTestRunnerWindowTestAccessor::SetTreeSelection(*Runner, UnmountedPlugin);

			// Asserting the label beside the tint is what keeps the two from ever disagreeing about which mode the button is in.
			TEST_REQUIRE_EQUAL_STRING(TEXT("The selection puts the button in mount mode"), FModularTestRunnerWindowTestAccessor::GetRunButtonLabel(*Runner).ToString(), TEXT("Mount (1)"));
			TEST_ASSERT_TRUE(TEXT("Mount mode leaves the icon untinted"), FModularTestRunnerWindowTestAccessor::GetRunAutomationIconColor(*Runner) == FSlateColor::UseForeground());
		});

		It(TEXT("Widget_MountButtonEnabledInMountMode"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::SetTreeSelection(*Runner, UnmountedPlugin);

			// The wall lives in MountPlugins' dispatch-busy guard, not the enable; parity with the Mount all button.
			TEST_ASSERT_TRUE(TEXT("Mount mode enables the button in-host"), FModularTestRunnerWindowTestAccessor::IsRunButtonEnabled(*Runner));
		});
	});

	// The backend flip that consumes these lives behind SetBackend's dispatch-busy guard, so the tree round trip is proven here instead.
	Describe(TEXT("CheckedTestKeys"), [this]()
	{
		It(TEXT("CheckedTestKeys_CaptureCollectsOnlyCheckedLeaves"), [this]()
		{
			const TSharedPtr<FPluginItem> Plugin = MakePlugin(TEXT("Plugin"), EPluginMountState::Mounted);
			const TSharedPtr<FSuiteItem> Suite = MakeSuiteItem();
			Plugin->AddChild(Suite);

			const TSharedPtr<FTestCaseItem> CheckedLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			const TSharedPtr<FTestCaseItem> ClearedLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			Suite->AddChild(CheckedLeaf);
			Suite->AddChild(ClearedLeaf);

			CheckedLeaf->SetChecked(true);
			ClearedLeaf->SetChecked(false);
			Suite->SetChecked(true);

			const TSet<FName> Captured = ModularTestRunnerUICore::CaptureCheckedTestKeys({ Plugin });

			TEST_ASSERT_EQUAL_INT(TEXT("Only the checked leaf is captured"), Captured.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The captured key names the checked leaf"), Captured.Contains(CheckedLeaf->GetPathKey()));
			TEST_ASSERT_FALSE(TEXT("The cleared leaf is left out"), Captured.Contains(ClearedLeaf->GetPathKey()));
			TEST_ASSERT_FALSE(TEXT("A checked container row is not a dispatchable leaf, so it is left out"), Captured.Contains(Suite->GetPathKey()));
		});

		It(TEXT("CheckedTestKeys_ApplyRestoresCapturedSelectionAndClearsTheRest"), [this]()
		{
			const TSharedPtr<FPluginItem> Plugin = MakePlugin(TEXT("Plugin"), EPluginMountState::Mounted);
			const TSharedPtr<FSuiteItem> Suite = MakeSuiteItem();
			Plugin->AddChild(Suite);

			const TSharedPtr<FTestCaseItem> KeptLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			const TSharedPtr<FTestCaseItem> RearmedLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUIFilterLeafTest>());
			Suite->AddChild(KeptLeaf);
			Suite->AddChild(RearmedLeaf);

			KeptLeaf->SetChecked(true);
			RearmedLeaf->SetChecked(false);

			const TSet<FName> Captured = ModularTestRunnerUICore::CaptureCheckedTestKeys({ Plugin });

			// A rebuild re-checks the whole run-by-default set, which is the state the reapply has to undo.
			KeptLeaf->SetChecked(true);
			RearmedLeaf->SetChecked(true);

			ModularTestRunnerUICore::ApplyCheckedTestKeys({ Plugin }, Captured);

			TEST_ASSERT_TRUE(TEXT("A captured leaf comes back checked"), KeptLeaf->IsChecked());
			TEST_ASSERT_FALSE(TEXT("A leaf the user had cleared does not survive the rebuild's defaults"), RearmedLeaf->IsChecked());
		});

		It(TEXT("CheckedTestKeys_ApplyDropsKeysTheTreeNoLongerCarries"), [this]()
		{
			const TSharedPtr<FPluginItem> Plugin = MakePlugin(TEXT("Plugin"), EPluginMountState::Mounted);
			const TSharedPtr<FSuiteItem> Suite = MakeSuiteItem();
			Plugin->AddChild(Suite);

			const TSharedPtr<FTestCaseItem> SurvivingLeaf = MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>());
			Suite->AddChild(SurvivingLeaf);

			SurvivingLeaf->SetChecked(false);

			TSet<FName> CapturedKeys;
			CapturedKeys.Add(SurvivingLeaf->GetPathKey());
			CapturedKeys.Add(FName(TEXT("ModularTest.Plugin.GoneSuite.GoneTest")));

			ModularTestRunnerUICore::ApplyCheckedTestKeys({ Plugin }, CapturedKeys);

			TEST_ASSERT_TRUE(TEXT("A key the rebuilt tree still carries is reapplied"), SurvivingLeaf->IsChecked());
			TEST_ASSERT_EQUAL_INT(TEXT("A key naming a row the rebuild dropped adds no row back"), Suite->GetChildren().Num(), 1);
		});
	});

	Describe(TEXT("RunConfigDialog"), [this]()
	{
		It(TEXT("Widget_RunConfig_PlayOpensPopupInRunMode"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_REQUIRE_FALSE(TEXT("No selection leaves the run button out of mount mode"), FModularTestRunnerWindowTestAccessor::GetRunButtonLabel(*Runner).ToString().Contains(TEXT("Mount")));
			TEST_REQUIRE_FALSE(TEXT("The popup is absent before the first click"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());

			FModularTestRunnerWindowTestAccessor::OnClickRunButton(*Runner);

			const TSharedPtr<SWindow> OpenedDialog = FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner);
			TEST_REQUIRE_TRUE(TEXT("A run-mode click opens the run config popup"), OpenedDialog.IsValid());
			TEST_ASSERT_EQUAL_STRING(TEXT("The popup carries the run configuration title"), OpenedDialog->GetTitle().ToString(), TEXT("Run Configuration"));

			FModularTestRunnerWindowTestAccessor::OnClickRunButton(*Runner);

			TEST_ASSERT_TRUE(TEXT("A second click focuses the open popup instead of spawning another"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner) == OpenedDialog);
		});

		It(TEXT("Widget_RunConfig_PlayOpensPopupWithoutDispatching"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			Suite->AddChild(MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>()));

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			// A checked, runnable tree is the only state in which a dispatching Play would actually dispatch, so the guard is worthless without it.
			TEST_REQUIRE_EQUAL_INT(TEXT("The tree carries a checked test Play could have dispatched"), ViewModel->GetCheckedTestItemsCount(), 1);
			TEST_REQUIRE_TRUE(TEXT("The viewmodel reports the run as startable"), ViewModel->CanRun());

			FModularTestRunnerWindowTestAccessor::OnClickRunButton(*Runner);

			TEST_ASSERT_TRUE(TEXT("Play opens the popup"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());
			TEST_ASSERT_FALSE(TEXT("Play never starts the run itself, however runnable the tree is"), ViewModel->IsRunning());
		});

		It(TEXT("Widget_RunConfig_MountModeBypassesPopup"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::SetTreeSelection(*Runner, UnmountedPlugin);
			TEST_REQUIRE_EQUAL_STRING(TEXT("A mountable selection puts the button in mount mode"), FModularTestRunnerWindowTestAccessor::GetRunButtonLabel(*Runner).ToString(), TEXT("Mount (1)"));

			FModularTestRunnerWindowTestAccessor::OnClickRunButton(*Runner);

			TEST_ASSERT_FALSE(TEXT("A mount-mode click never opens the run config popup"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());
			TEST_ASSERT_EQUAL_STRING(TEXT("The click leaves the button in mount mode"), FModularTestRunnerWindowTestAccessor::GetRunButtonLabel(*Runner).ToString(), TEXT("Mount (1)"));
		});

		It(TEXT("Widget_RunConfig_RunCarriesRunCountAndClosesPopup"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TOptional<int32> SavedRunCount = ReadPersistedRunCount();
			ClearPersistedRunCount();
			ON_SCOPE_EXIT
			{
				RestorePersistedRunCount(SavedRunCount);
			};

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*Runner);

			const TSharedPtr<SModularTestRunConfigDialog> Dialog = FindRunConfigDialog(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts the run config dialog"), Dialog.IsValid());

			TEST_ASSERT_TRUE(TEXT("The backend control lives in the popup"), HasBackendControl(Dialog.ToSharedRef()));
			TEST_ASSERT_FALSE(TEXT("The toolbar no longer carries its own backend control"), HasBackendControl(Runner));
			TEST_ASSERT_EQUAL_STRING(TEXT("The popup summarises the checked count it is about to run"), FModularTestRunConfigDialogTestAccessor::GetCheckedTestsSummary(*Dialog).ToString(), TEXT("0 tests checked"));

			// The spec host always reads dispatch-busy, so the popup opens here in exactly the state a user sees during someone else's run.
			TEST_REQUIRE_FALSE(TEXT("Run is disabled while the host reports a dispatch in flight"), FModularTestRunConfigDialogTestAccessor::IsRunEnabled(*Dialog));
			// The host's dispatch is not this window's run, so the tooltip has to name someone else's run rather than blame a mount or a local Stop.
			TEST_ASSERT_EQUAL_STRING(TEXT("The disabled Run button says why it is disabled"), FModularTestRunConfigDialogTestAccessor::GetRunButtonToolTip(*Dialog).ToString(), TEXT("Another test run is in progress. Wait for it to finish."));

			FModularTestRunConfigDialogTestAccessor::OnRunCountChanged(*Dialog, 3);

			const TSharedPtr<SSpinBox<int32>> RunCountSpinBox = FindRunCountSpinBox(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts a run count spin box"), RunCountSpinBox.IsValid());

			// The null-renderer host never runs the prepass that binds Slate attributes, so force one before reading the value.
			RunCountSpinBox->SlatePrepass();

			TEST_ASSERT_EQUAL_INT(TEXT("The spin box renders the configured run count"), RunCountSpinBox->GetValue(), 3);
			TEST_ASSERT_EQUAL_INT(TEXT("The configured run count reaches the dispatch state the run params read"), ViewModel->GetRunCount(), 3);

			// The spin box can be collapsed behind Advanced, so the multiplier has to reach the always-visible summary line.
			TEST_ASSERT_EQUAL_STRING(TEXT("A run count above one is surfaced on the summary line"), FModularTestRunConfigDialogTestAccessor::GetCheckedTestsSummary(*Dialog).ToString(), TEXT("0 tests checked, 3 passes"));

			FModularTestRunConfigDialogTestAccessor::OnClickRun(*Dialog);

			TEST_ASSERT_FALSE(TEXT("Run closes the popup"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());
			TEST_ASSERT_FALSE(TEXT("An empty checked set dispatches nothing"), ViewModel->IsRunning());
		});

		It(TEXT("Widget_RunConfig_RunCountClampsToTheSupportedRange"), [this]()
		{
			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			// The spin box bounds are a UI courtesy; callers reaching the setter directly must not be able to arm a session-long pass loop.
			ViewModel->SetRunCount(MAX_int32);
			TEST_ASSERT_EQUAL_INT(TEXT("A huge run count clamps to the supported maximum"), ViewModel->GetRunCount(), ModularTestRunnerUICore::MaxRunCount);

			ViewModel->SetRunCount(0);
			TEST_ASSERT_EQUAL_INT(TEXT("A zero run count clamps to the supported minimum"), ViewModel->GetRunCount(), ModularTestRunnerUICore::MinRunCount);

			ViewModel->SetRunCount(-5);
			TEST_ASSERT_EQUAL_INT(TEXT("A negative run count clamps to the supported minimum"), ViewModel->GetRunCount(), ModularTestRunnerUICore::MinRunCount);

			ViewModel->SetRunCount(7);
			TEST_ASSERT_EQUAL_INT(TEXT("An in-range run count is kept as given"), ViewModel->GetRunCount(), 7);
		});

		It(TEXT("Widget_RunConfig_SummaryReadsSingularForOneCheckedTest"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			Suite->AddChild(MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>()));

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*Runner);

			const TSharedPtr<SModularTestRunConfigDialog> Dialog = FindRunConfigDialog(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts the run config dialog"), Dialog.IsValid());

			TEST_ASSERT_EQUAL_STRING(TEXT("A single checked test reads singular"), FModularTestRunConfigDialogTestAccessor::GetCheckedTestsSummary(*Dialog).ToString(), TEXT("1 test checked"));

			// The default run count carries no multiplier to surface, so the section stays out of the way.
			const TSharedPtr<SExpandableArea> AdvancedArea = FindAdvancedArea(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts the advanced section"), AdvancedArea.IsValid());
			TEST_ASSERT_FALSE(TEXT("A default run count leaves the advanced section collapsed"), AdvancedArea->IsExpanded());
		});

		It(TEXT("Widget_RunConfig_CancelDispatchesNothing"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TOptional<int32> SavedRunCount = ReadPersistedRunCount();
			ClearPersistedRunCount();
			ON_SCOPE_EXIT
			{
				RestorePersistedRunCount(SavedRunCount);
			};

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*Runner);

			const TSharedPtr<SModularTestRunConfigDialog> Dialog = FindRunConfigDialog(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts the run config dialog"), Dialog.IsValid());

			FModularTestRunConfigDialogTestAccessor::OnRunCountChanged(*Dialog, 7);
			FModularTestRunConfigDialogTestAccessor::OnClickCancel(*Dialog);

			TEST_ASSERT_FALSE(TEXT("Cancel closes the popup"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());
			TEST_ASSERT_FALSE(TEXT("Cancel dispatches nothing"), ViewModel->IsRunning());
			// Cancel is not a rollback: a committed edit stays committed, and this one was never committed to begin with.
			TEST_ASSERT_FALSE(TEXT("An uncommitted spin box change was never written, so nothing is persisted"), ReadPersistedRunCount().IsSet());
		});

		It(TEXT("Widget_RunConfig_PersistsLastUsedRunCount"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TOptional<int32> SavedRunCount = ReadPersistedRunCount();
			const TOptional<FString> SavedBackend = ReadPersistedBackend();
			ClearPersistedRunCount();
			ClearPersistedBackend();
			ON_SCOPE_EXIT
			{
				RestorePersistedRunCount(SavedRunCount);
				RestorePersistedBackend(SavedBackend);
			};

			const TSharedRef<FModularTestViewModel> RunViewModel = MakeShared<FModularTestViewModel>();

			const TSharedRef<SModularTestRunnerWindow> RunRunner = SNew(SModularTestRunnerWindow).InjectedViewModel(RunViewModel);
			const TSharedRef<SWindow> RunHostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ RunRunner ];
			FSlateApplication::Get().AddWindow(RunHostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*RunRunner);
				FSlateApplication::Get().DestroyWindowImmediately(RunHostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*RunRunner);
			};

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*RunRunner);

			const TSharedPtr<SModularTestRunConfigDialog> RunDialog = FindRunConfigDialog(*RunRunner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts the run config dialog"), RunDialog.IsValid());

			// Committing the edit is the whole interaction: the value has to survive even though this popup is abandoned rather than run.
			FModularTestRunConfigDialogTestAccessor::OnRunCountCommitted(*RunDialog, 4);

			const TOptional<int32> PersistedAfterCommit = ReadPersistedRunCount();
			TEST_REQUIRE_TRUE(TEXT("Committing the run count writes the editor config without a run"), PersistedAfterCommit.IsSet());
			TEST_ASSERT_EQUAL_INT(TEXT("The persisted run count matches the committed one"), PersistedAfterCommit.GetValue(), 4);

			FModularTestRunConfigDialogTestAccessor::OnClickCancel(*RunDialog);
			TEST_ASSERT_EQUAL_INT(TEXT("Cancelling the popup does not roll the committed run count back"), ReadPersistedRunCount().Get(0), 4);

			// A viewmodel the window did not inject hydrates through Initialize, so the reload half drives that path rather than the dialog.
			const TSharedRef<FModularTestViewModel> ReloadViewModel = MakeShared<FModularTestViewModel>();

			TEST_REQUIRE_EQUAL_INT(TEXT("A fresh viewmodel starts at the run count default"), ReloadViewModel->GetRunCount(), 1);

			ReloadViewModel->Initialize();
			TEST_ASSERT_EQUAL_INT(TEXT("Initialize hydrates the last-used run count from the editor config"), ReloadViewModel->GetRunCount(), 4);

			// A config file is hand-editable, so hydration has to survive a value no spin box could have produced.
			WritePersistedRunCount(999999);

			const TSharedRef<FModularTestViewModel> ClampedViewModel = MakeShared<FModularTestViewModel>();
			ClampedViewModel->Initialize();

			TEST_ASSERT_EQUAL_INT(TEXT("An out-of-range persisted run count hydrates clamped"), ClampedViewModel->GetRunCount(), ModularTestRunnerUICore::MaxRunCount);

			const TSharedRef<SModularTestRunnerWindow> ReloadRunner = SNew(SModularTestRunnerWindow).InjectedViewModel(ReloadViewModel);
			const TSharedRef<SWindow> ReloadHostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ ReloadRunner ];
			FSlateApplication::Get().AddWindow(ReloadHostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*ReloadRunner);
				FSlateApplication::Get().DestroyWindowImmediately(ReloadHostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*ReloadRunner);
			};

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*ReloadRunner);

			const TSharedPtr<SModularTestRunConfigDialog> ReloadDialog = FindRunConfigDialog(*ReloadRunner);
			TEST_REQUIRE_TRUE(TEXT("The fresh popup hosts the run config dialog"), ReloadDialog.IsValid());

			TEST_ASSERT_EQUAL_INT(TEXT("The popup opens on the hydrated run count"), FModularTestRunConfigDialogTestAccessor::GetRunCount(*ReloadDialog), 4);
			TEST_ASSERT_EQUAL_STRING(TEXT("The hydrated multiplier is visible on the summary line"), FModularTestRunConfigDialogTestAccessor::GetCheckedTestsSummary(*ReloadDialog).ToString(), TEXT("0 tests checked, 4 passes"));

			// A hydrated multiplier the user cannot see is the trap; the section holding its control has to open with it.
			const TSharedPtr<SExpandableArea> AdvancedArea = FindAdvancedArea(*ReloadRunner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts the advanced section"), AdvancedArea.IsValid());
			TEST_ASSERT_TRUE(TEXT("A non-default hydrated run count opens the advanced section"), AdvancedArea->IsExpanded());
		});

		It(TEXT("Widget_RunConfig_EscapeCancelsAndEnterRespectsRunEnablement"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TOptional<int32> SavedRunCount = ReadPersistedRunCount();
			ClearPersistedRunCount();
			ON_SCOPE_EXIT
			{
				RestorePersistedRunCount(SavedRunCount);
			};

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*Runner);

			const TSharedPtr<SModularTestRunConfigDialog> Dialog = FindRunConfigDialog(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The popup hosts the run config dialog"), Dialog.IsValid());
			TEST_REQUIRE_FALSE(TEXT("Run is disabled while the host reports a dispatch in flight"), FModularTestRunConfigDialogTestAccessor::IsRunEnabled(*Dialog));

			const FKeyEvent EnterEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
			const FReply EnterReply = FModularTestRunConfigDialogTestAccessor::OnKeyDown(*Dialog, EnterEvent);

			TEST_ASSERT_FALSE(TEXT("Enter never starts a run the Run button itself refuses"), EnterReply.IsEventHandled());
			TEST_ASSERT_TRUE(TEXT("Enter on a disabled Run leaves the popup open"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());
			TEST_ASSERT_FALSE(TEXT("Enter on a disabled Run persists nothing"), ReadPersistedRunCount().IsSet());

			const FKeyEvent EscapeEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0);
			const FReply EscapeReply = FModularTestRunConfigDialogTestAccessor::OnKeyDown(*Dialog, EscapeEvent);

			TEST_ASSERT_TRUE(TEXT("Escape is consumed by the popup"), EscapeReply.IsEventHandled());
			TEST_ASSERT_FALSE(TEXT("Escape closes the popup"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());
			TEST_ASSERT_FALSE(TEXT("Escape takes the cancel path, so it dispatches nothing"), ViewModel->IsRunning());
		});

		It(TEXT("Widget_RunConfig_RunningRunKeepsStopBehavior"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				DestroyRunConfigDialog(*Runner);
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::SetViewModelRunning(*Runner, true);

			TEST_ASSERT_TRUE(TEXT("A live run keeps the button clickable so it can stop the run"), FModularTestRunnerWindowTestAccessor::IsRunButtonEnabled(*Runner));

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*Runner);
			TEST_ASSERT_FALSE(TEXT("The popup never opens while a run is live"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());

			FModularTestRunnerWindowTestAccessor::SetViewModelRunning(*Runner, false);

			FModularTestRunnerWindowTestAccessor::OpenRunConfigDialog(*Runner);
			TEST_ASSERT_TRUE(TEXT("Clearing the run flag is what lets the popup open, so the block above is not vacuous"), FModularTestRunnerWindowTestAccessor::GetRunConfigWindow(*Runner).IsValid());
		});
	});

	Describe(TEXT("RunTabs"), [this]()
	{
		It(TEXT("Widget_RunTabs_ColdWindowShowsNoStrip"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			const TSharedPtr<SModularTestRunTabs> Tabs = FModularTestRunnerWindowTestAccessor::GetRunTabs(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The window hosts the run tabs shell"), Tabs.IsValid());

			TEST_ASSERT_EQUAL_INT(TEXT("A cold window carries no run tabs"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 0);
			TEST_ASSERT_TRUE(TEXT("No runs collapse the tab strip, so the cold window renders as before"), FModularTestRunTabsTestAccessor::GetTabStripVisibility(*Tabs) == EVisibility::Collapsed);
			TEST_ASSERT_EQUAL_INT(TEXT("The Tests view is the active content"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 0);
		});

		It(TEXT("Widget_RunTabs_RunningFlagCreatesAndSelectsTab"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			Suite->AddChild(MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>()));

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			// The staged flag stands in for a dispatched run; RunCheckedTests refuses while it is set, so this covers the tab gate, not the dispatch.
			FModularTestRunnerWindowTestAccessor::SetViewModelRunning(*Runner, true);
			FModularTestRunnerWindowTestAccessor::HandleRunConfigAccepted(*Runner);

			const TSharedPtr<SModularTestRunTabs> Tabs = FModularTestRunnerWindowTestAccessor::GetRunTabs(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The window hosts the run tabs shell"), Tabs.IsValid());

			TEST_REQUIRE_EQUAL_INT(TEXT("An accept with the run reporting as running creates its tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 1);
			TEST_ASSERT_EQUAL_INT(TEXT("The new run tab is selected"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 1);
			TEST_ASSERT_TRUE(TEXT("A run tab shows the tab strip"), FModularTestRunTabsTestAccessor::GetTabStripVisibility(*Tabs) == EVisibility::Visible);
			TEST_ASSERT_TRUE(TEXT("The created tab is the live one"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 0));
			TEST_ASSERT_EQUAL_STRING(TEXT("The first tab takes the first run ordinal"), FModularTestRunTabsTestAccessor::GetRunTabLabel(*Tabs, 0), TEXT("Run 1"));
			TEST_ASSERT_TRUE(TEXT("The tab header names the config the run was started with"), FModularTestRunTabsTestAccessor::GetRunTabHeaderText(*Tabs, 0).ToString().Contains(TEXT("1 test - InProcess - started ")));
			TEST_ASSERT_TRUE(TEXT("The window wires the tab Stop to its cancel path"), FModularTestRunTabsTestAccessor::IsStopRunRequestedBound(*Tabs));
		});

		It(TEXT("Widget_RunTabs_RefusedDispatchLeavesNoTab"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			TEST_REQUIRE_FALSE(TEXT("Nothing is checked, so the accept's dispatch will refuse"), ViewModel->CanRun());

			FModularTestRunnerWindowTestAccessor::HandleRunConfigAccepted(*Runner);

			const TSharedPtr<SModularTestRunTabs> Tabs = FModularTestRunnerWindowTestAccessor::GetRunTabs(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The window hosts the run tabs shell"), Tabs.IsValid());

			TEST_ASSERT_EQUAL_INT(TEXT("A refused dispatch leaves no tab behind"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 0);
			TEST_ASSERT_TRUE(TEXT("The strip stays collapsed with nothing to show"), FModularTestRunTabsTestAccessor::GetTabStripVisibility(*Tabs) == EVisibility::Collapsed);
		});

		It(TEXT("Widget_RunTabs_ExternalRunCreatesNoTab"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			FModularTestRunnerWindowTestAccessor::ApplyLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("RunTest"), 12.0, 0.0));

			const TSharedPtr<SModularTestRunTabs> Tabs = FModularTestRunnerWindowTestAccessor::GetRunTabs(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The window hosts the run tabs shell"), Tabs.IsValid());

			TEST_ASSERT_TRUE(TEXT("A run this window never started still pins the status row"), FModularTestRunnerWindowTestAccessor::GetLiveStatusRowVisibility(*Runner) == EVisibility::Visible);
			TEST_ASSERT_EQUAL_INT(TEXT("A run this window never started opens no tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 0);
			TEST_ASSERT_TRUE(TEXT("The strip stays collapsed for an external run"), FModularTestRunTabsTestAccessor::GetTabStripVisibility(*Tabs) == EVisibility::Collapsed);
		});

		It(TEXT("Widget_RunTabs_LiveProgressRoutesToTheLiveTabAndFreezesOnCompletion"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedPtr<FSuiteItem> Suite = AttachFixtureSuite(ViewModel);
			TEST_REQUIRE_TRUE(TEXT("The fixture viewmodel exposes a registry root to host the tree under"), Suite.IsValid());

			Suite->AddChild(MakeTestLeaf(GetDefault<UModularTestRunnerUISmokeTest>()));

			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			FModularTestRunnerWindowTestAccessor::SetViewModelRunning(*Runner, true);
			FModularTestRunnerWindowTestAccessor::HandleRunConfigAccepted(*Runner);

			const TSharedPtr<SModularTestRunTabs> Tabs = FModularTestRunnerWindowTestAccessor::GetRunTabs(*Runner);
			TEST_REQUIRE_TRUE(TEXT("The window hosts the run tabs shell"), Tabs.IsValid());
			TEST_REQUIRE_EQUAL_INT(TEXT("The accepted run created its tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 1);
			TEST_REQUIRE_TRUE(TEXT("The created tab is live"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 0));

			FModularTestRunnerWindowTestAccessor::ApplyLiveStatusSnapshot(*Runner, FModularTestLiveStatus());
			TEST_ASSERT_TRUE(TEXT("An idle snapshot while the run has not started reporting leaves the tab live, because the dispatch can lag the accept"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 0));

			FModularTestRunnerWindowTestAccessor::ApplyLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("RunTest"), 5.0, 0.0));
			TEST_ASSERT_EQUAL_STRING(TEXT("A running snapshot lands its counts and phase on the live tab"), FModularTestRunTabsTestAccessor::GetRunTabProgressText(*Tabs, 0).ToString(), TEXT("2 / 12 tests - RunTest"));

			// The viewmodel flag stays staged, so only the reported run going idle can be what freezes the tab here.
			FModularTestRunnerWindowTestAccessor::ApplyLiveStatusSnapshot(*Runner, FModularTestLiveStatus());

			TEST_ASSERT_FALSE(TEXT("An idle snapshot freezes a tab whose run already reported, even while the viewmodel flag lags"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 0));
			TEST_ASSERT_EQUAL_STRING(TEXT("The frozen tab keeps its last live counts"), FModularTestRunTabsTestAccessor::GetRunTabProgressText(*Tabs, 0).ToString(), TEXT("2 / 12 tests - finished"));
			TEST_ASSERT_TRUE(TEXT("A frozen tab can close"), FModularTestRunTabsTestAccessor::CanCloseRunTab(*Tabs, 0));

			FModularTestRunnerWindowTestAccessor::HandleRunConfigAccepted(*Runner);
			TEST_REQUIRE_EQUAL_INT(TEXT("A second accept staged the follow-up tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 2);
			TEST_REQUIRE_TRUE(TEXT("The follow-up tab is live and its run never reported"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 1));

			FModularTestRunnerWindowTestAccessor::SetViewModelRunning(*Runner, false);
			FModularTestRunnerWindowTestAccessor::ApplyLiveStatusSnapshot(*Runner, FModularTestLiveStatus());

			TEST_ASSERT_FALSE(TEXT("An idle snapshot with no viewmodel run freezes a tab whose run never reported"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 1));
		});

		It(TEXT("Widget_RunTabs_SecondRunFreezesTheFirst"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the run tabs"), FSlateApplication::IsInitialized());

			const TSharedRef<SModularTestRunTabs> Tabs = SNew(SModularTestRunTabs)
				.TestsContent()
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("Tests content")))
				];

			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Tabs ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
			};

			Tabs->AddRunTab(MakeRunTabConfig());
			TEST_REQUIRE_EQUAL_INT(TEXT("The first run created its tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 1);

			Tabs->UpdateLiveProgress(MakeRunningStatus(TEXT("RunTest"), 5.0, 0.0));
			TEST_ASSERT_EQUAL_STRING(TEXT("Pushed progress lands on the live tab"), FModularTestRunTabsTestAccessor::GetRunTabProgressText(*Tabs, 0).ToString(), TEXT("2 / 12 tests - RunTest"));

			FModularTestRunTabConfig PassesConfig = MakeRunTabConfig();
			PassesConfig.RunCount = 3;
			Tabs->AddRunTab(PassesConfig);

			TEST_REQUIRE_EQUAL_INT(TEXT("The second run accumulates a second tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 2);
			TEST_ASSERT_FALSE(TEXT("Only the newest tab can be live, so a new run freezes its predecessor"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 0));
			TEST_ASSERT_TRUE(TEXT("The new tab is the live one"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 1));
			TEST_ASSERT_EQUAL_INT(TEXT("The new tab is selected"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 2);
			TEST_ASSERT_EQUAL_STRING(TEXT("The frozen tab keeps its snapshot readable"), FModularTestRunTabsTestAccessor::GetRunTabProgressText(*Tabs, 0).ToString(), TEXT("2 / 12 tests - finished"));
			TEST_ASSERT_EQUAL_STRING(TEXT("The second tab takes the next run ordinal"), FModularTestRunTabsTestAccessor::GetRunTabLabel(*Tabs, 1), TEXT("Run 2"));
			TEST_ASSERT_TRUE(TEXT("A multi-pass config is named on the header"), FModularTestRunTabsTestAccessor::GetRunTabHeaderText(*Tabs, 1).ToString().Contains(TEXT("1 test, 3 passes - InProcess - started ")));

			FModularTestLiveStatus SecondProgress = MakeRunningStatus(TEXT("SuiteSetup"), 5.0, 900.0);
			SecondProgress.CompletedTests = 7;
			Tabs->UpdateLiveProgress(SecondProgress);

			TEST_ASSERT_EQUAL_STRING(TEXT("New progress lands on the new live tab"), FModularTestRunTabsTestAccessor::GetRunTabProgressText(*Tabs, 1).ToString(), TEXT("7 / 12 tests - SuiteSetup"));
			TEST_ASSERT_EQUAL_STRING(TEXT("The new run's progress never mutates the frozen tab"), FModularTestRunTabsTestAccessor::GetRunTabProgressText(*Tabs, 0).ToString(), TEXT("2 / 12 tests - finished"));

			Tabs->FreezeLiveTab();
			TEST_REQUIRE_FALSE(TEXT("The explicit freeze lands on the live tab"), FModularTestRunTabsTestAccessor::IsRunTabLive(*Tabs, 1));

			FModularTestLiveStatus OrphanProgress = MakeRunningStatus(TEXT("RunTest"), 5.0, 0.0);
			OrphanProgress.CompletedTests = 9;
			Tabs->UpdateLiveProgress(OrphanProgress);

			TEST_ASSERT_EQUAL_STRING(TEXT("Progress with no live tab is dropped, never misrouted to a frozen one"), FModularTestRunTabsTestAccessor::GetRunTabProgressText(*Tabs, 1).ToString(), TEXT("7 / 12 tests - finished"));
		});

		It(TEXT("Widget_RunTabs_LiveTabRefusesCloseUntilFrozen"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the run tabs"), FSlateApplication::IsInitialized());

			const TSharedRef<SModularTestRunTabs> Tabs = SNew(SModularTestRunTabs)
				.TestsContent()
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("Tests content")))
				];

			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Tabs ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
			};

			Tabs->AddRunTab(MakeRunTabConfig());
			TEST_REQUIRE_EQUAL_INT(TEXT("The run created its tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 1);

			// The runner can refuse a dispatch async with nothing ever reported; such a tab must stay dismissable by hand.
			TEST_ASSERT_TRUE(TEXT("A live tab whose run has not reported can close"), FModularTestRunTabsTestAccessor::CanCloseRunTab(*Tabs, 0));

			Tabs->UpdateLiveProgress(MakeRunningStatus(TEXT("RunTest"), 5.0, 0.0));

			TEST_ASSERT_FALSE(TEXT("A live tab with a reporting run cannot close"), FModularTestRunTabsTestAccessor::CanCloseRunTab(*Tabs, 0));

			FModularTestRunTabsTestAccessor::ClickCloseRunTab(*Tabs, 0);
			TEST_REQUIRE_EQUAL_INT(TEXT("The close click on a reporting live tab is refused"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 1);

			Tabs->FreezeLiveTab();
			TEST_REQUIRE_TRUE(TEXT("The frozen tab reports closable"), FModularTestRunTabsTestAccessor::CanCloseRunTab(*Tabs, 0));

			FModularTestRunTabsTestAccessor::ClickCloseRunTab(*Tabs, 0);
			TEST_ASSERT_EQUAL_INT(TEXT("Closing a frozen tab releases its snapshot"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 0);
			TEST_ASSERT_TRUE(TEXT("Closing the last tab collapses the strip"), FModularTestRunTabsTestAccessor::GetTabStripVisibility(*Tabs) == EVisibility::Collapsed);
			TEST_ASSERT_EQUAL_INT(TEXT("The Tests view takes the selection back"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 0);
		});

		It(TEXT("Widget_RunTabs_CloseKeepsTheActiveTabSelected"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the run tabs"), FSlateApplication::IsInitialized());

			const TSharedRef<SModularTestRunTabs> Tabs = SNew(SModularTestRunTabs)
				.TestsContent()
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("Tests content")))
				];

			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Tabs ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
			};

			Tabs->AddRunTab(MakeRunTabConfig());
			Tabs->FreezeLiveTab();
			Tabs->AddRunTab(MakeRunTabConfig());
			Tabs->FreezeLiveTab();
			Tabs->AddRunTab(MakeRunTabConfig());
			Tabs->FreezeLiveTab();

			TEST_REQUIRE_EQUAL_INT(TEXT("Three frozen tabs accumulated"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 3);
			TEST_REQUIRE_EQUAL_INT(TEXT("The newest tab is selected"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 3);

			FModularTestRunTabsTestAccessor::ClickCloseRunTab(*Tabs, 0);
			TEST_REQUIRE_EQUAL_INT(TEXT("The earlier tab closed"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 2);

			TEST_ASSERT_EQUAL_INT(TEXT("Closing an earlier tab keeps the selected tab selected"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 2);
			TEST_ASSERT_EQUAL_STRING(TEXT("The selected tab is still the newest run"), FModularTestRunTabsTestAccessor::GetRunTabLabel(*Tabs, 1), TEXT("Run 3"));

			FModularTestRunTabsTestAccessor::ClickCloseRunTab(*Tabs, 1);

			TEST_ASSERT_EQUAL_INT(TEXT("Closing the selected tab falls back to the Tests view"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 0);
			TEST_REQUIRE_EQUAL_INT(TEXT("One tab remains"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 1);

			FModularTestRunTabsTestAccessor::SelectRunTab(*Tabs, 0);
			TEST_ASSERT_EQUAL_INT(TEXT("A remaining tab can be reselected"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 1);

			FModularTestRunTabsTestAccessor::SelectTestsTab(*Tabs);
			TEST_ASSERT_EQUAL_INT(TEXT("The Tests tab can be reselected"), FModularTestRunTabsTestAccessor::GetActiveSwitcherIndex(*Tabs), 0);
		});

		It(TEXT("Widget_RunTabs_StopShowsOnLiveTabAndRoutes"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the run tabs"), FSlateApplication::IsInitialized());

			int32 StopRequestCount = 0;

			const TSharedRef<SModularTestRunTabs> Tabs = SNew(SModularTestRunTabs)
				.OnStopRunRequested(SModularTestRunTabs::FOnStopRunRequested::CreateLambda([&StopRequestCount]() { ++StopRequestCount; }))
				.TestsContent()
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("Tests content")))
				];

			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Tabs ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
			};

			Tabs->AddRunTab(MakeRunTabConfig());
			TEST_REQUIRE_EQUAL_INT(TEXT("The run created its tab"), FModularTestRunTabsTestAccessor::GetRunTabCount(*Tabs), 1);

			TEST_ASSERT_TRUE(TEXT("The live tab offers Stop"), FModularTestRunTabsTestAccessor::GetStopButtonVisibility(*Tabs, 0) == EVisibility::Visible);

			const FReply StopReply = FModularTestRunTabsTestAccessor::ClickStop(*Tabs);
			TEST_ASSERT_TRUE(TEXT("The Stop click is handled"), StopReply.IsEventHandled());
			TEST_ASSERT_EQUAL_INT(TEXT("Stop routes to the window's cancel delegate"), StopRequestCount, 1);

			Tabs->FreezeLiveTab();
			TEST_ASSERT_TRUE(TEXT("A finished run offers no Stop"), FModularTestRunTabsTestAccessor::GetStopButtonVisibility(*Tabs, 0) == EVisibility::Collapsed);
		});
	});

	Describe(TEXT("LiveStatusRow"), [this]()
	{
		It(TEXT("Widget_LiveStatusRowCollapsesUntilRunning"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, FModularTestLiveStatus());
			TEST_ASSERT_TRUE(TEXT("An idle snapshot collapses the row instead of leaving a blank strip"), FModularTestRunnerWindowTestAccessor::GetLiveStatusRowVisibility(*Runner) == EVisibility::Collapsed);

			// Nothing about this window's own run state changes across the two reads, so only the injected snapshot can drive them.
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("SuiteSetup"), 145.0, 900.0));
			TEST_ASSERT_TRUE(TEXT("A running snapshot pins the row"), FModularTestRunnerWindowTestAccessor::GetLiveStatusRowVisibility(*Runner) == EVisibility::Visible);

			const FString Headline = FModularTestRunnerWindowTestAccessor::GetLiveStatusHeadline(*Runner).ToString();
			TEST_ASSERT_TRUE(TEXT("The pinned headline names the live phase"), Headline.Contains(TEXT("SuiteSetup")));
			TEST_ASSERT_TRUE(TEXT("The pinned headline clocks the phase against its budget"), Headline.Contains(TEXT("/900s")));
		});

		It(TEXT("Widget_LiveStatusBarSwitchesBudgetToRunCount"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			// Count mode reads 2 of 12; each count-mode snapshot below is phase-less or unbudgeted, so drift cannot change its mode or bring a time reading near that fill.
			const float ExpectedRunFill = 2.0f / 12.0f;

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, FModularTestLiveStatus());
			TEST_ASSERT_TRUE(TEXT("An idle snapshot collapses the bar"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetVisibility(*Runner) == EVisibility::Collapsed);

			FModularTestLiveStatus Stale = MakeRunningStatus(TEXT("SuiteSetup"), 450.0, 900.0);
			Stale.PhaseDisplayName.Reset();
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, Stale);

			TEST_ASSERT_TRUE(TEXT("A phase-less snapshot still shows a bar rather than leaving a gap mid-run"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetVisibility(*Runner) == EVisibility::Visible);
			const TOptional<float> StaleFill = FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetFraction(*Runner);
			TEST_REQUIRE_TRUE(TEXT("A phase-less snapshot reports a fraction"), StaleFill.IsSet());
			TEST_ASSERT_TRUE(TEXT("A phase-less snapshot counts tests instead of filling from a lingering phase stamp"), FMath::IsNearlyEqual(StaleFill.GetValue(), ExpectedRunFill, 0.01f));

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("SuiteSetup"), 450.0, 900.0));
			TEST_ASSERT_TRUE(TEXT("A live phase shows the budget bar"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetVisibility(*Runner) == EVisibility::Visible);

			const TOptional<float> HalfSpent = FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetFraction(*Runner);
			TEST_REQUIRE_TRUE(TEXT("A budgeted phase reports a fraction"), HalfSpent.IsSet());
			TEST_ASSERT_TRUE(TEXT("Half the budget elapsed reads as a half-filled bar"), FMath::IsNearlyEqual(HalfSpent.GetValue(), 0.5f, 0.01f));

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("RunTest"), 12.0, 0.0));
			TEST_ASSERT_TRUE(TEXT("An unbudgeted phase still shows the bar"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetVisibility(*Runner) == EVisibility::Visible);
			const TOptional<float> UnbudgetedFill = FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetFraction(*Runner);
			TEST_REQUIRE_TRUE(TEXT("An unbudgeted phase reports a fraction from the run count"), UnbudgetedFill.IsSet());
			TEST_ASSERT_TRUE(TEXT("An unbudgeted phase counts tests"), FMath::IsNearlyEqual(UnbudgetedFill.GetValue(), ExpectedRunFill, 0.01f));

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("SuiteSetup"), 1.0, 900.0));
			TEST_ASSERT_TRUE(TEXT("A fresh suite phase shows the bar from its first second"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetVisibility(*Runner) == EVisibility::Visible);
			const TOptional<float> FreshSuiteFill = FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetFraction(*Runner);
			TEST_REQUIRE_TRUE(TEXT("A fresh suite phase reports a fraction"), FreshSuiteFill.IsSet());
			TEST_ASSERT_TRUE(TEXT("A fresh suite phase takes its budget, so the bar reads near empty rather than at the run count"), FreshSuiteFill.GetValue() < ExpectedRunFill);

			FModularTestLiveStatus Uncounted = MakeRunningStatus(TEXT("RunTest"), 145.0, 0.0);
			Uncounted.CompletedTests = 0;
			Uncounted.TotalTests = 0;
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, Uncounted);
			TEST_ASSERT_TRUE(TEXT("A run counting no tests still shows the bar"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetVisibility(*Runner) == EVisibility::Visible);
			TEST_ASSERT_FALSE(TEXT("A run counting no tests leaves the fraction unset so the bar runs as a marquee"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetFraction(*Runner).IsSet());
		});

		It(TEXT("Widget_LiveStatusBudgetColorFlipsPastBudget"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("SuiteSetup"), 145.0, 900.0));
			TEST_ASSERT_TRUE(TEXT("A phase inside its budget fills in the ordinary bar color"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetColor(*Runner) == FStyleColors::Primary);

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("SuiteSetup"), 1000.0, 900.0));
			TEST_ASSERT_TRUE(TEXT("A phase past its budget fills in the warning color"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetColor(*Runner) == FStyleColors::Warning);

			// Amber has to mean "past a budget", so a bar counting tests keeps the ordinary color however stale its stamp reads.
			FModularTestLiveStatus StaleOverBudget = MakeRunningStatus(TEXT("SuiteSetup"), 1000.0, 900.0);
			StaleOverBudget.PhaseDisplayName.Reset();
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, StaleOverBudget);
			TEST_ASSERT_TRUE(TEXT("A phase-less bar counting tests never borrows the over-budget warning color"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetColor(*Runner) == FStyleColors::Primary);

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("RunTest"), 145.0, 0.0));
			TEST_ASSERT_TRUE(TEXT("An unbudgeted test phase counts tests in the ordinary color"), FModularTestRunnerWindowTestAccessor::GetLiveStatusBudgetColor(*Runner) == FStyleColors::Primary);
		});

		It(TEXT("Widget_LiveStatusDetailLineCollapsesWhenEmpty"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			const FModularTestLiveStatus WithoutDetail = MakeRunningStatus(TEXT("SuiteSetup"), 145.0, 900.0);
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, WithoutDetail);
			TEST_ASSERT_TRUE(TEXT("An empty detail leaves no blank second line"), FModularTestRunnerWindowTestAccessor::GetLiveStatusDetailVisibility(*Runner) == EVisibility::Collapsed);

			FModularTestLiveStatus WithDetail = WithoutDetail;
			WithDetail.DetailText = TEXT("server ready 1/1, clients ready 0/2");
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, WithDetail);

			TEST_ASSERT_TRUE(TEXT("A populated detail shows the second line"), FModularTestRunnerWindowTestAccessor::GetLiveStatusDetailVisibility(*Runner) == EVisibility::Visible);
			TEST_ASSERT_EQUAL_STRING(TEXT("The detail line renders the snapshot text verbatim"), FModularTestRunnerWindowTestAccessor::GetLiveStatusDetailText(*Runner).ToString(), TEXT("server ready 1/1, clients ready 0/2"));
		});

		It(TEXT("Widget_LiveStatusHeadlineReadsCancellingOnStop"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, MakeRunningStatus(TEXT("SuiteSetup"), 145.0, 900.0));
			TEST_REQUIRE_TRUE(TEXT("The headline names the phase before the cancel"), FModularTestRunnerWindowTestAccessor::GetLiveStatusHeadline(*Runner).ToString().Contains(TEXT("SuiteSetup")));

			FModularTestRunnerWindowTestAccessor::SetCancelRequested(*Runner, true);
			TEST_ASSERT_EQUAL_STRING(TEXT("A requested cancel replaces the whole headline"), FModularTestRunnerWindowTestAccessor::GetLiveStatusHeadline(*Runner).ToString(), TEXT("Cancelling..."));
			TEST_ASSERT_TRUE(TEXT("The row stays pinned through the cancel so the wait stays visible"), FModularTestRunnerWindowTestAccessor::GetLiveStatusRowVisibility(*Runner) == EVisibility::Visible);
		});

		It(TEXT("Widget_LiveRowMarkerFollowsTheSnapshot"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			const TSharedRef<SModularTestRunnerWindow> Runner = SNew(SModularTestRunnerWindow).InjectedViewModel(ViewModel);
			const TSharedRef<SWindow> HostWindow = SNew(SWindow).ClientSize(FVector2D(800.0, 600.0)) [ Runner ];
			FSlateApplication::Get().AddWindow(HostWindow, false);
			ON_SCOPE_EXIT
			{
				FSlateApplication::Get().DestroyWindowImmediately(HostWindow);
				FModularTestRunnerWindowTestAccessor::ReleaseViewModel(*Runner);
			};

			FModularTestRunnerWindowTestAccessor::PauseLiveStatusPolling(*Runner);

			const FString LiveTestPath = TEXT("ModularTest.FixturePlugin.FixtureSuite.FixtureTest");

			// A test-phase age stays far from the threshold because the wall clock moves between injection and read; tier-1 pins own the boundary.
			FModularTestLiveStatus TestPhase = MakeRunningStatus(TEXT("RunTest"), 145.0, 900.0);
			TestPhase.CurrentTestPath = LiveTestPath;
			TestPhase.SuiteDisplayName = TEXT("FixtureSuite");
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, TestPhase);

			TEST_ASSERT_TRUE(TEXT("The running test row shows its marker"), FModularTestRunnerWindowTestAccessor::GetLiveTestRowVisibility(*Runner, LiveTestPath) == EVisibility::Visible);
			TEST_ASSERT_TRUE(TEXT("Every other test row stays unmarked"), FModularTestRunnerWindowTestAccessor::GetLiveTestRowVisibility(*Runner, TEXT("ModularTest.FixturePlugin.FixtureSuite.OtherTest")) == EVisibility::Collapsed);
			TEST_ASSERT_TRUE(TEXT("A test phase leaves the owning suite row unmarked"), FModularTestRunnerWindowTestAccessor::GetLiveSuiteRowVisibility(*Runner, TEXT("FixtureSuite")) == EVisibility::Collapsed);
			TEST_ASSERT_FALSE(TEXT("A test phase well past the threshold clocks the marked row"), FModularTestRunnerWindowTestAccessor::GetLiveRowElapsedText(*Runner).ToString().IsEmpty());

			// This age sits below the threshold on purpose: a suite phase clocks regardless, so the read proves the bypass rather than the threshold.
			FModularTestLiveStatus SuitePhase = MakeRunningStatus(TEXT("SuiteSetup"), 0.5, 900.0);
			SuitePhase.CurrentTestPath = LiveTestPath;
			SuitePhase.SuiteDisplayName = TEXT("FixtureSuite");
			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, SuitePhase);

			TEST_ASSERT_TRUE(TEXT("A suite phase moves the marker onto the suite row"), FModularTestRunnerWindowTestAccessor::GetLiveSuiteRowVisibility(*Runner, TEXT("FixtureSuite")) == EVisibility::Visible);
			TEST_ASSERT_TRUE(TEXT("A suite phase takes the marker off the test row its path still names"), FModularTestRunnerWindowTestAccessor::GetLiveTestRowVisibility(*Runner, LiveTestPath) == EVisibility::Collapsed);
			TEST_ASSERT_FALSE(TEXT("A suite phase clocks its row from the first second, with no threshold to cross"), FModularTestRunnerWindowTestAccessor::GetLiveRowElapsedText(*Runner).ToString().IsEmpty());

			FModularTestRunnerWindowTestAccessor::SetLiveStatusSnapshot(*Runner, FModularTestLiveStatus());

			TEST_ASSERT_TRUE(TEXT("An idle snapshot marks no test row"), FModularTestRunnerWindowTestAccessor::GetLiveTestRowVisibility(*Runner, LiveTestPath) == EVisibility::Collapsed);
			TEST_ASSERT_TRUE(TEXT("An idle snapshot marks no suite row"), FModularTestRunnerWindowTestAccessor::GetLiveSuiteRowVisibility(*Runner, TEXT("FixtureSuite")) == EVisibility::Collapsed);
			TEST_ASSERT_EQUAL_STRING(TEXT("An idle snapshot prints no clock"), FModularTestRunnerWindowTestAccessor::GetLiveRowElapsedText(*Runner).ToString(), TEXT(""));
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}
