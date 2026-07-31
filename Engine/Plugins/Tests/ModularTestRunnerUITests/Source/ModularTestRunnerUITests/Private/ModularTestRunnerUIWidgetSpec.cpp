// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunnerUIWidgetSpec.h"
#include "ModularTestRunnerUITests.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularTestRunnerUIWidgetSpec)

#if WITH_MODULAR_TEST_RUNNER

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

void FModularTestRunnerWindowTestAccessor::ReleaseViewModel(SModularTestRunnerWindow& Window)
{
	Window.ViewModel.Reset();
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
			FPlatformApplicationMisc::ClipboardPaste(Pasted);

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
			FPlatformApplicationMisc::ClipboardPaste(PastedAfterCtrlC);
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
			FPlatformApplicationMisc::ClipboardPaste(PastedAfterPlainC);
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
