// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Framework/Docking/SDockingTabStack.h"
#include "Framework/Docking/SDockingTabWell.h"
#include "Layout/WidgetPath.h"
#include "Misc/ScopeExit.h"
#include "SlateDockingTestHelpers.h"
#include "SlateWidgetTestHelpers.h"
#include "Widgets/SWindow.h"

// Tests for reordering a tab within its tab well (Framework/Docking/SDockingTabWell.cpp): the dragged tab is out of the well's tabs until it is
// dropped, and the stack content can be refreshed at any time meanwhile (e.g. by SDockTab::SetContent).

namespace UE::Slate::Test::DockingTabWell
{
	constexpr EAutomationTestFlags TestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	const FName TabIds[] = { TEXT("SlateDockingTabWellTest_Tab0"), TEXT("SlateDockingTabWellTest_Tab1"), TEXT("SlateDockingTabWellTest_Tab2") };

	bool IsWidgetUnder(const TSharedRef<SWidget>& Widget, const TSharedRef<SWidget>& Ancestor)
	{
		for (TSharedPtr<SWidget> Current = Widget->GetParentWidget(); Current.IsValid(); Current = Current->GetParentWidget())
		{
			if (Current == Ancestor)
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Restores a stack of NumTabs tabs, brings the tab at DraggedTabIndex to the front and starts reordering it within the well
	 * (the tab manager does not allow tabs to leave their well, so the well captures the mouse instead of starting a drag and drop),
	 * then refreshes the stack content and checks that it still shows the dragged tab.
	 */
	void TestRefreshWhileReordering(FAutomationTestBase& Test, int32 NumTabs, int32 DraggedTabIndex)
	{
		using namespace UE::Slate::Test::DockingHelpers;

		const TSharedRef<FSlateVirtualUserHandle> VirtualUser = FSlateApplication::Get().FindOrCreateVirtualUser(9);
		const int32 UserIndex = VirtualUser->GetUserIndex();
		const TSharedPtr<FSlateUser> User = FSlateApplication::Get().GetUser(UserIndex);
		const uint32 PointerIndex = FSlateApplication::CursorPointerIndex;
		if (!Test.TestTrue(TEXT("The virtual user exists"), User.IsValid()))
		{
			return;
		}
		// FindOrCreateVirtualUser can return a user that is in use (e.g. by a widget interaction component); don't steal its captures.
		if (User->HasAnyCapture())
		{
			Test.AddInfo(TEXT("Skipped: virtual user 9 already has a pointer capture."));
			return;
		}

		const TConstArrayView<FName> StackTabIds(TabIds, NumTabs);
		FTestDockingLayout Docking(StackTabIds);
		Docking.TabManager->SetCanDoDragOperation(false);
		const TSharedRef<FTabManager::FStack> Stack = FTabManager::NewStack();
		for (const FName TabId : StackTabIds)
		{
			Stack->AddTab(TabId, ETabState::OpenedTab);
		}
		ON_SCOPE_EXIT
		{
			User->ReleaseAllCapture();
		};

		const bool bRestored = Docking.Restore(Stack);
		const TSharedPtr<SDockTab> DraggedTab = Docking.FindTab(TabIds[DraggedTabIndex]);
		const TSharedPtr<SDockingTabWell> TabWell = DraggedTab.IsValid() ? DraggedTab->GetParent() : TSharedPtr<SDockingTabWell>();
		const TSharedPtr<SDockingTabStack> TabStack = DraggedTab.IsValid() ? DraggedTab->GetParentDockTabStack() : TSharedPtr<SDockingTabStack>();
		if (!Test.TestTrue(TEXT("The layout was restored"), bRestored)
			|| !Test.TestTrue(TEXT("The dragged tab is in a tab well"), TabWell.IsValid() && TabStack.IsValid()))
		{
			return;
		}
		TabWell->BringTabToFront(DraggedTab);
		const TSharedRef<SWidget> DraggedTabContent = Docking.TabContents.FindChecked(TabIds[DraggedTabIndex]);
		const bool bShowsDraggedTabContent = IsWidgetUnder(DraggedTabContent, TabStack.ToSharedRef());
		if (!Test.TestTrue(TEXT("The stack shows the content of the tab about to be dragged"), bShowsDraggedTabContent))
		{
			return;
		}

		const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2f(64.f, 64.f));
		const FWidgetPath WellPath = UE::Slate::Test::WidgetHelpers::MakeDetachedPath(Window, TabWell.ToSharedRef());
		const FVector2f Position(10.f, 10.f);
		const TSet<FKey> PressedButtons = { EKeys::LeftMouseButton };
		FPointerEvent MouseEvent(
			(uint32)UserIndex, PointerIndex, Position, Position, PressedButtons, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
		MouseEvent.SetEventPath(WellPath);

		const FReply Reply = TabWell->StartDraggingTab(DraggedTab.ToSharedRef(), FVector2D(0.5, 0.5), MouseEvent);
		if (!Test.TestTrue(TEXT("Reordering within the well captures the mouse"), Reply.GetMouseCaptor() == TabWell)
			|| !Test.TestTrue(TEXT("The well took the capture"), User->SetPointerCaptor(PointerIndex, TabWell.ToSharedRef(), WellPath)))
		{
			return;
		}

		TabWell->RefreshParentContent();
		Test.TestTrue(TEXT("The dragged tab is still the foreground tab"), TabWell->GetForegroundTab() == DraggedTab);
		Test.TestTrue(TEXT("The stack still shows the content of the dragged tab"), IsWidgetUnder(DraggedTabContent, TabStack.ToSharedRef()));
	}
}

// While the last tab is reordered, its foreground index is one past the end of the well's tabs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateDockingTabWellRefreshWhileReorderingLastTabTest, "Slate.Docking.TabWell.RefreshWhileReorderingLastTab",
	UE::Slate::Test::DockingTabWell::TestFlags)
bool FSlateDockingTabWellRefreshWhileReorderingLastTabTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized."));
		return true;
	}
	UE::Slate::Test::DockingTabWell::TestRefreshWhileReordering(*this, /*NumTabs*/ 2, /*DraggedTabIndex*/ 1);
	return true;
}

// While a tab in the middle is reordered, its foreground index points at the next tab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateDockingTabWellRefreshWhileReorderingMiddleTabTest, "Slate.Docking.TabWell.RefreshWhileReorderingMiddleTab",
	UE::Slate::Test::DockingTabWell::TestFlags)
bool FSlateDockingTabWellRefreshWhileReorderingMiddleTabTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized."));
		return true;
	}
	UE::Slate::Test::DockingTabWell::TestRefreshWhileReordering(*this, /*NumTabs*/ 3, /*DraggedTabIndex*/ 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
