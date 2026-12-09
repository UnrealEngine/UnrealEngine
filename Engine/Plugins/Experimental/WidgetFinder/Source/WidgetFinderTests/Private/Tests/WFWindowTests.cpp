// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "CQTest.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Internationalization/Text.h"
#include "Layout/WidgetPath.h"
#include "Math/Vector2D.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Timespan.h"
#include "Shared/WFTestScope.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "WFSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::WidgetFinderTests::Windows
{
	inline const TCHAR* FirstWindowTitle = TEXT("WidgetFinderWindowTestFirst");
	inline const TCHAR* SecondWindowTitle = TEXT("WidgetFinderWindowTestSecond");

	/** The window fields an agent lists top-level windows with, on two windows the test opens. */
	TEST_CLASS_WITH_FLAGS(WidgetFinderWindows, "Editor.WidgetFinder.Windows", WidgetFinderTestFlags)
	{
		FTestScope Scope;
		TSharedPtr<SWindow> First;
		TSharedPtr<SWindow> Second;

		/** A menu opened from the first window, dismissed after the test, and the text it shows. */
		TSharedPtr<IMenu> Menu;
		TSharedPtr<STextBlock> MenuText;

		/** Active before the test, and made active again after it. */
		TSharedPtr<SWindow> ActiveBefore;

		/** Whether the editor was the application in front before the test, restored after it. */
		bool bApplicationWasActive = true;

		/**
		 * Focus goes to the button when the window is activated, as it goes to some content in a real window.
		 * With nothing to take it, focus lands on the window itself, and the focus change alone has the store read it again.
		 */
		static TSharedRef<SWindow> OpenWindow(const TCHAR* Title)
		{
			const TSharedRef<SButton> Button = SNew(SButton).Text(FText::FromString(Title));
			const TSharedRef<SWindow> Window = SNew(SWindow)
				.Title(FText::FromString(Title))
				.ClientSize(FVector2f(200.f, 100.f))
				[
					Button
				];
			Window->SetWidgetToFocusOnActivate(Button);
			FSlateApplication::Get().AddWindow(Window);
			return Window;
		}

		static void Activate(const TSharedPtr<SWindow>& Window)
		{
			const FWindowActivateEvent Event(FWindowActivateEvent::EA_Activate, Window.ToSharedRef());
			FSlateApplication::Get().ProcessWindowActivatedEvent(Event);
		}

		/** Is the menu's own window the one Slate calls active, as it is once the menu holds the focus? */
		bool IsMenuWindowActiveForSlate() const
		{
			const TSharedPtr<SWindow> MenuWindow = Menu.IsValid() ? Menu->GetOwnedWindow() : nullptr;
			return MenuWindow.IsValid() && FSlateApplication::Get().GetActiveTopLevelWindow() == MenuWindow;
		}

		/** How many rows of the window with that title match Inner, or INDEX_NONE when the query is rejected. */
		static int32 CountWindows(const TCHAR* Title, const TCHAR* Inner)
		{
			const FWidgetFinderQueryResponse Response = RunQuery(FString::Printf(TEXT("and(windowtitle(%s), %s)"), Title, Inner));
			return Response.bSuccess ? Response.TotalMatchCount : INDEX_NONE;
		}

		BEFORE_EACH()
		{
			// Taken first: the fixture's own window can become the active one.
			ActiveBefore = FSlateApplication::Get().GetActiveTopLevelWindow();
			bApplicationWasActive = FSlateApplication::Get().IsActive();

			// A window is only active while its application is in front, which a test run in the background is not.
			FSlateApplication::Get().ProcessApplicationActivationEvent(true);

			Scope.Setup();
			First = OpenWindow(FirstWindowTitle);
			Second = OpenWindow(SecondWindowTitle);
			TickSlate();
		}

		AFTER_EACH()
		{
			if (Menu.IsValid())
			{
				Menu->Dismiss();
				Menu.Reset();
			}
			MenuText.Reset();
			for (TSharedPtr<SWindow>* Window : { &First, &Second })
			{
				if (Window->IsValid())
				{
					(*Window)->RequestDestroyWindow();
					Window->Reset();
				}
			}
			if (ActiveBefore.IsValid())
			{
				Activate(ActiveBefore);
				ActiveBefore.Reset();
			}
			FSlateApplication::Get().ProcessApplicationActivationEvent(bApplicationWasActive);
			Scope.TearDown();
		}

		TEST_METHOD(WindowFields_AreOnTopLevelWindowsOnly)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(*)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					const FWidgetFinderQueryResponse Response = RunQueryWithFields(
						FString::Printf(TEXT("and(windowtitle(%s), windowactive(*))"), FirstWindowTitle),
						{ FName("windowregular"), FName("windowtype"), FName("windowtitle"), FName("type") });
					ASSERT_THAT(AreEqual(1, Response.TotalMatchCount, TEXT("Only the window itself has the window fields, not its content")));
					const FWidgetFinderQueryMatch& Match = Response.Results[0];
					ASSERT_THAT(AreEqual(FString(TEXT("SWindow")), FieldString(Match, TEXT("type"))));
					ASSERT_THAT(AreEqual(FString(FirstWindowTitle), FieldString(Match, TEXT("windowtitle"))));
					ASSERT_THAT(AreEqual(FString(TEXT("Normal")), FieldString(Match, TEXT("windowtype"))));
					ASSERT_THAT(AreEqual(1, CountWindows(FirstWindowTitle, TEXT("windowregular(true)")), TEXT("A plain window is a regular one")));
					ASSERT_THAT(AreEqual(0, CountWindows(FirstWindowTitle, TEXT("windowtype(Menu)"))));
					ASSERT_THAT(AreEqual(0, CountWindows(FirstWindowTitle, TEXT("any(Normal)")),
						TEXT("The window fields are not searched by a bare word")));
				});
		}

		/** Activating a window invalidates neither it nor the one it replaces, so only the watcher brings the change to the store. */
		TEST_METHOD(WindowActive_FollowsTheActiveWindow)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(*)")) == 1
						&& CountWindows(SecondWindowTitle, TEXT("windowactive(*)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					Activate(First);
				})
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(true)")) == 1
						&& CountWindows(SecondWindowTitle, TEXT("windowactive(false)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					Activate(Second);
				})
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(false)")) == 1
						&& CountWindows(SecondWindowTitle, TEXT("windowactive(true)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					ASSERT_THAT(IsTrue(FSlateApplication::Get().GetActiveTopLevelWindow() == Second));
					ASSERT_THAT(AreEqual(1, RunQuery(TEXT("windowactive(true)")).TotalMatchCount, TEXT("One window is active at a time")));
				});
		}

		/** Slate keeps its active window while another application is in front, where no window receives the user's input. */
		TEST_METHOD(WindowActive_IsFalseWhileAnotherApplicationIsInFront)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(*)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					Activate(First);
				})
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(true)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					FSlateApplication::Get().ProcessApplicationActivationEvent(false);
				})
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(false)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(0, RunQuery(TEXT("windowactive(true)")).TotalMatchCount,
						TEXT("No window is active while the application is not")));
					FSlateApplication::Get().ProcessApplicationActivationEvent(true);
				})
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(true)")) == 1;
				}, FTimespan::FromSeconds(10.0));
		}

		/**
		 * Slate makes the menu's own window the active one once the menu takes the focus.
		 * The window the user is working in is still the one the menu was opened from.
		 */
		TEST_METHOD(WindowActive_StaysOnTheWindowAMenuWasOpenedFrom)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(*)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					Activate(First);
				})
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(true)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					const TSharedRef<SButton> MenuButton = SNew(SButton)
						[
							SAssignNew(MenuText, STextBlock).Text(FText::FromString(TEXT("WFTestMenuItem")))
						];
					Menu = FSlateApplication::Get().PushMenu(First->GetContent(), FWidgetPath(), MenuButton,
						First->GetPositionInScreen(), FPopupTransitionEffect(FPopupTransitionEffect::None), /*bFocusImmediately*/ true);
					ASSERT_THAT(IsTrue(Menu.IsValid()));
				})
				.Until([]()
				{
					TickSlate();
					return RunQuery(TEXT("text(WFTestMenuItem)")).TotalMatchCount >= 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					// The store only changes on a flush. This text reaching it proves one ran with the menu holding the focus.
					if (IsMenuWindowActiveForSlate())
					{
						MenuText->SetText(FText::FromString(TEXT("WFTestMenuItemFocused")));
					}
				})
				.Until([this]()
				{
					TickSlate();
					return !IsMenuWindowActiveForSlate() || RunQuery(TEXT("text(WFTestMenuItemFocused)")).TotalMatchCount >= 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					if (!IsMenuWindowActiveForSlate())
					{
						TestRunner->AddInfo(TEXT("Skipped: the menu did not get a window of its own holding the focus here."));
						return;
					}

					ASSERT_THAT(AreEqual(1, CountWindows(FirstWindowTitle, TEXT("windowactive(true)")),
						TEXT("The window the menu was opened from stays the active one")));
					ASSERT_THAT(AreEqual(1, RunQuery(TEXT("windowactive(true)")).TotalMatchCount, TEXT("And the menu's window is not")));
				});
		}

		/** A minimized window is out of any painted window, where a row keeps what was last read: its window state must still follow. */
		TEST_METHOD(WindowActive_IsFalseOnceTheWindowIsMinimized)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(*)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					Activate(First);
				})
				.Until([]()
				{
					TickSlate();
					return CountWindows(FirstWindowTitle, TEXT("windowactive(true)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					First->Minimize();
				})
				.Until([this]()
				{
					TickSlate();

					// Without a native window to minimize there is nothing to check: the last step says so.
					return !First->IsWindowMinimized() || CountWindows(FirstWindowTitle, TEXT("windowactive(false)")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					if (!First->IsWindowMinimized())
					{
						TestRunner->AddInfo(TEXT("Skipped: the window cannot be minimized here."));
						return;
					}
					ASSERT_THAT(AreEqual(0, RunQuery(TEXT("windowactive(true)")).TotalMatchCount, TEXT("A minimized window is not the active one")));
					First->Restore();
				});
		}
	};
}
