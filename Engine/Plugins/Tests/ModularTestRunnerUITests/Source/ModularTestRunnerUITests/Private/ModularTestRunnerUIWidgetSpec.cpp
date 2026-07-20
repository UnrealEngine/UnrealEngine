// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunnerUIWidgetSpec.h"
#include "ModularTestRunnerUITests.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularTestRunnerUIWidgetSpec)

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestLog.h"
#include "ModularTestViewModel.h"
#include "TestItems.h"
#include "TestItemDetails.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Framework/MultiBox/MultiBoxDefs.h"
#include "IDetailsView.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SWindow.h"

FModularTestViewModel* FModularTestRunnerWindowTestAccessor::GetViewModel(const SModularTestRunnerWindow& Window)
{
	return Window.ViewModel.Get();
}

FText FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(const SModularTestRunnerWindow& Window)
{
	return Window.OnGetCheckedTestsCount();
}

FReply FModularTestRunnerWindowTestAccessor::OnClickRunButton(const SModularTestRunnerWindow& Window)
{
	return Window.OnClickRunButton();
}

ECheckBoxState FModularTestRunnerWindowTestAccessor::GetCheckState(const SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	return Window.GetCheckState(Item);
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

void FModularTestRunnerWindowTestAccessor::SetCheckStateForAllItems(SModularTestRunnerWindow& Window, bool bCheckAllItems)
{
	Window.SetCheckStateForAllItems(bCheckAllItems);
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

TSharedRef<ITableRow> FModularTestRunnerWindowTestAccessor::GenerateItemRow(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
{
	return Window.OnGenerateRow(Item, Window.TreeView.ToSharedRef());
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

	// Bound Slate attributes stay at their default until a prepass runs the binding, which the null-renderer host never does for these rows.
	bool IsRowCheckboxEnabled(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
	{
		const TSharedRef<ITableRow> Row = FModularTestRunnerWindowTestAccessor::GenerateItemRow(Window, Item);

		const TSharedPtr<SWidget> CheckBox = FindDescendantWidget(Row->AsWidget(), TEXT("SCheckBox"));
		if (!CheckBox.IsValid())
		{
			return false;
		}

		CheckBox->SlatePrepass();

		return CheckBox->IsEnabled();
	}

	int32 CountContextMenuEntries(SModularTestRunnerWindow& Window, const FTestItemPtr& Item)
	{
		FModularTestRunnerWindowTestAccessor::SetTreeSelection(Window, Item);

		const TSharedPtr<SWidget> Menu = FModularTestRunnerWindowTestAccessor::OnContextMenuOpening(Window);
		if (!Menu.IsValid())
		{
			return -1;
		}

		const TSharedPtr<SWidget> MultiBoxWidget = FindDescendantWidget(Menu.ToSharedRef(), TEXT("SMultiBoxWidget"));
		if (!MultiBoxWidget.IsValid())
		{
			return -1;
		}

		int32 EntryCount = 0;
		for (const TSharedRef<const FMultiBlock>& Block : StaticCastSharedPtr<SMultiBoxWidget>(MultiBoxWidget)->GetMultiBox()->GetBlocks())
		{
			if (Block->GetType() == EMultiBlockType::MenuEntry)
			{
				++EntryCount;
			}
		}

		return EntryCount;
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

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
			ViewModel->Refresh();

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

			// The -nullrhi host never arranges the window (geometry stays 0x0), so these asserts read handler-mutated state, not pumped layout.
			const FText CheckedCount = FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner);
			TEST_ASSERT_EQUAL_STRING(TEXT("Hosted window's run-count handler reads the injected fixture (empty Refresh leaves nothing checked)"), CheckedCount.ToString(), TEXT("0"));

			const TArray<FTestItemPtr>& Roots = ViewModel->GetRootItems();
			if (Roots.Num() > 0)
			{
				FModularTestRunnerWindowTestAccessor::OnFilterTextChanged(*Runner, FText::GetEmpty());
				FModularTestRunnerWindowTestAccessor::OnSelectionChanged(*Runner, Roots[0]);

				const FTestItemPtr Selected = FModularTestRunnerWindowTestAccessor::GetSelectedItem(*Runner);
				const int32 VisibleRoots = FModularTestRunnerWindowTestAccessor::GetFilteredRootItems(*Runner).Num();
				UE_LOGF(LogModularTest, Display, "[WidgetHostProbe] roots=%d visibleRoots=%d selectionMatches=%d", Roots.Num(), VisibleRoots, Selected == Roots[0] ? 1 : 0);
			}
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

	Describe(TEXT("OnGenerateRow"), [this]()
	{
		It(TEXT("Widget_UnmountedAndMountFailedRowsDisableCheckbox"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);
			const TSharedPtr<FPluginItem> MountFailedPlugin = MakePlugin(TEXT("MountFailedPlugin"), EPluginMountState::MountFailed);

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

			TEST_ASSERT_FALSE(TEXT("An unmounted plugin row renders a disabled checkbox"), IsRowCheckboxEnabled(*Runner, UnmountedPlugin));
			TEST_ASSERT_FALSE(TEXT("A mount-failed plugin row renders a disabled checkbox"), IsRowCheckboxEnabled(*Runner, MountFailedPlugin));
			TEST_ASSERT_TRUE(TEXT("A mounted plugin with tests renders an enabled checkbox"), IsRowCheckboxEnabled(*Runner, MountedPlugin));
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

			// One checked test path plus the suite's setup/teardown lifecycle pair.
			TEST_ASSERT_EQUAL_STRING(TEXT("The count label reflects the checked test and its lifecycle pair"), FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner).ToString(), TEXT("3"));

			Leaf->SetChecked(false);
			TEST_ASSERT_EQUAL_STRING(TEXT("Unchecking the only test zeroes the count label"), FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner).ToString(), TEXT("0"));

			Leaf->SetChecked(true);
			TEST_ASSERT_EQUAL_STRING(TEXT("Re-checking the test restores the count label"), FModularTestRunnerWindowTestAccessor::OnGetCheckedTestsCount(*Runner).ToString(), TEXT("3"));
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

	Describe(TEXT("OnContextMenuOpening"), [this]()
	{
		It(TEXT("Widget_ContextMenuContentsPerRowTypeAndMountState"), [this]()
		{
			TEST_REQUIRE_TRUE(TEXT("FSlateApplication is initialized before hosting the runner window"), FSlateApplication::IsInitialized());

			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();

			const TSharedPtr<FPluginItem> MountedPlugin = MakePlugin(TEXT("MountedPlugin"), EPluginMountState::Mounted);
			const TSharedPtr<FPluginItem> UnmountedPlugin = MakePlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);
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

			TEST_ASSERT_EQUAL_INT(TEXT("A mounted plugin menu offers copy-name only"), CountContextMenuEntries(*Runner, MountedPlugin), 1);
			TEST_ASSERT_EQUAL_INT(TEXT("A mountable plugin menu adds a mount entry"), CountContextMenuEntries(*Runner, UnmountedPlugin), 2);
			TEST_ASSERT_EQUAL_INT(TEXT("A suite menu offers copy-name and open-in-IDE"), CountContextMenuEntries(*Runner, Suite), 2);
			TEST_ASSERT_EQUAL_INT(TEXT("A test menu offers copy-name, open-in-IDE and copy-command"), CountContextMenuEntries(*Runner, Test), 3);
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
#endif // WITH_MODULAR_TEST_RUNNER
}
