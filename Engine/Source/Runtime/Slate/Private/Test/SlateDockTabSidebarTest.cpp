// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/SDockingArea.h"
#include "Framework/Docking/SDockingTabStack.h"
#include "SlateDockingTestHelpers.h"

// Tests for closing a docking tab that is in a dock area sidebar (Widgets/Docking/SDockTab.cpp, Framework/Docking/STabSidebar.cpp).

namespace UE::Slate::Test::DockTabSidebar
{
	constexpr EAutomationTestFlags TestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	const FName SidebarTabId(TEXT("SlateDockTabSidebarTest_SidebarTab"));
	const FName OpenedTabId(TEXT("SlateDockTabSidebarTest_OpenedTab"));
}

// A pinned sidebar tab closes, leaves the sidebar and is unpinned when its OnTabClosed callback detaches it from its stack.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateDockTabSidebarCloseDetachedByOnTabClosedTest, "Slate.Docking.Sidebar.CloseTabDetachedByOnTabClosed",
	UE::Slate::Test::DockTabSidebar::TestFlags)
bool FSlateDockTabSidebarCloseDetachedByOnTabClosedTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::DockTabSidebar;
	using namespace UE::Slate::Test::DockingHelpers;

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized."));
		return true;
	}

	FTestDockingLayout Docking({ SidebarTabId, OpenedTabId });
	const bool bRestored = Docking.Restore(FTabManager::NewStack()
		->AddTab(OpenedTabId, ETabState::OpenedTab)
		->AddTab(SidebarTabId, ETabState::SidebarTab, ESidebarLocation::Left, 0.2f, /*bPinnedInSidebar*/ true));
	const TSharedPtr<SDockTab> SidebarTab = Docking.FindTab(SidebarTabId);
	if (!TestTrue(TEXT("The layout was restored"), bRestored)
		|| !TestTrue(TEXT("The sidebar tab is live"), SidebarTab.IsValid())
		|| !TestTrue(TEXT("The sidebar tab has a parent stack"), SidebarTab->GetParentDockTabStack().IsValid()))
	{
		return false;
	}
	const TSharedPtr<SDockingTabStack> Stack = SidebarTab->GetParentDockTabStack();
	const TSharedPtr<SDockingArea> DockArea = Stack->GetDockArea();
	if (!TestTrue(TEXT("The tab is in the sidebar of its dock area"), DockArea.IsValid() && DockArea->IsTabInSidebar(SidebarTab.ToSharedRef()))
		|| !TestTrue(TEXT("The tab is pinned in the sidebar"), Stack->IsTabPinnedInSidebar(SidebarTab.ToSharedRef())))
	{
		return false;
	}

	int32 NumOnTabClosedCalls = 0;
	SidebarTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda([&NumOnTabClosedCalls](TSharedRef<SDockTab> ClosedTab)
	{
		++NumOnTabClosedCalls;
		// A sidebar tab is parented to the well of its stack without being one of its tabs; clearing that parent detaches it.
		ClosedTab->SetParent();
	}));

	TestTrue(TEXT("The tab can be closed"), SidebarTab->RequestCloseTab());
	TestEqual(TEXT("OnTabClosed calls"), NumOnTabClosedCalls, 1);
	TestFalse(TEXT("The callback detached the tab from its stack"), SidebarTab->GetParentDockTabStack().IsValid());
	TestFalse(TEXT("The detached tab is no longer listed in the sidebar"), DockArea->IsTabInSidebar(SidebarTab.ToSharedRef()));
	TestFalse(TEXT("The stack that held the tab no longer has it pinned"), Stack->IsTabPinnedInSidebar(SidebarTab.ToSharedRef()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
