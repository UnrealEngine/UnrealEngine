// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantNotificationSettings.h"
#include "AIAssistantPageNotifications.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	namespace
	{
		FShowNotificationRequest MakeRequest(const TCHAR* Id)
		{
			FShowNotificationRequest Request;
			Request.Id = Id;
			Request.Message = TEXT("Conversation needs your attention");
			Request.ConfirmLabel = TEXT("Open conversation");
			return Request;
		}
	}

	BEGIN_DEFINE_SPEC(
		FAIAssistantPageNotificationsSpec,
		"AIAssistant.Assistant.PageNotifications",
		AIAssistantTest::Flags)

		bool bPanelVisible = false;
		bool bCursorOverPopups = false;
		// The user's own preference, put back after each test.
		bool bSavedShowPopups = true;
		// Each call to the panel and to a confirm callback, in order.
		TArray<FString> Calls;
		TSharedPtr<FPageNotifications> Notifications;

		bool CanUseSlate()
		{
			if (FSlateApplication::IsInitialized() && FSlateNotificationManager::Get().AreNotificationsAllowed())
			{
				return true;
			}
			AddInfo(TEXT("Skipped: Slate notifications are not available."));
			return false;
		}

		TFunction<void()> RecordConfirm(const TCHAR* Name)
		{
			return [this, Recorded = FString(Name)]() -> void
			{
				Calls.Add(Recorded);
			};
		}

	END_DEFINE_SPEC(FAIAssistantPageNotificationsSpec)

	void FAIAssistantPageNotificationsSpec::Define()
	{
		BeforeEach([this]() -> void
		{
			bPanelVisible = false;
			bCursorOverPopups = false;
			Calls.Reset();
			bSavedShowPopups = GetDefault<UAIAssistantNotificationSettings>()->bShowPopups;
			GetMutableDefault<UAIAssistantNotificationSettings>()->bShowPopups = true;
			Notifications = MakeShared<FPageNotifications>(
				[this]() -> bool
				{
					return bPanelVisible;
				},
				[this]() -> void
				{
					Calls.Add(TEXT("ShowPanel"));
				},
				[this](const SNotificationItem&) -> bool
				{
					return bCursorOverPopups;
				});
		});

		AfterEach([this]() -> void
		{
			Notifications.Reset();
			GetMutableDefault<UAIAssistantNotificationSettings>()->bShowPopups = bSavedShowPopups;
		});

		It(TEXT("brings the panel forward before the page's action on confirm"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("ConfirmA")));
			Notifications->Show(MakeRequest(TEXT("b")), RecordConfirm(TEXT("ConfirmB")));
			if (!TestTrue(TEXT("Open"), Notifications->IsOpen(TEXT("a")) && Notifications->IsOpen(TEXT("b"))))
			{
				return;
			}
			Notifications->Confirm(TEXT("a"));
			TestEqual(TEXT("Calls"), Calls, TArray<FString>{TEXT("ShowPanel"), TEXT("ConfirmA")});
			TestFalse(TEXT("Closed"), Notifications->IsOpen(TEXT("a")));
			// The panel comes forward, so the other pop-up goes too, without its action.
			TestFalse(TEXT("OtherClosed"), Notifications->IsOpen(TEXT("b")));

			// A second click on a closing pop-up does nothing.
			Notifications->Confirm(TEXT("a"));
			TestEqual(TEXT("NumCalls"), Calls.Num(), 2);
		});

		It(TEXT("updates an open pop-up with the same ID in place"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("First")));
			const TSharedPtr<SNotificationItem> First = Notifications->FindItem(TEXT("a"));
			FShowNotificationRequest Update = MakeRequest(TEXT("a"));
			Update.Message = TEXT("2 conversations need your attention");
			Notifications->Show(Update, RecordConfirm(TEXT("Second")));
			if (!TestTrue(TEXT("Opened"), First.IsValid()))
			{
				return;
			}
			TestTrue(TEXT("SamePopup"), Notifications->FindItem(TEXT("a")) == First);
			Notifications->Confirm(TEXT("a"));
			TestEqual(TEXT("Calls"), Calls, TArray<FString>{TEXT("ShowPanel"), TEXT("Second")});
		});

		It(TEXT("replaces an open pop-up whose buttons change"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("First")));
			const TSharedPtr<SNotificationItem> First = Notifications->FindItem(TEXT("a"));
			FShowNotificationRequest Update = MakeRequest(TEXT("a"));
			Update.ConfirmLabel = TEXT("Open assistant");
			Notifications->Show(Update, RecordConfirm(TEXT("Second")));
			if (!TestTrue(TEXT("Opened"), First.IsValid() && Notifications->IsOpen(TEXT("a"))))
			{
				return;
			}
			TestFalse(TEXT("SamePopup"), Notifications->FindItem(TEXT("a")) == First);
			Notifications->Confirm(TEXT("a"));
			TestEqual(TEXT("Calls"), Calls, TArray<FString>{TEXT("ShowPanel"), TEXT("Second")});
		});

		It(TEXT("closes an open pop-up when a request with its ID does not show"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("First")));
			if (!TestTrue(TEXT("Opened"), Notifications->IsOpen(TEXT("a"))))
			{
				return;
			}
			bPanelVisible = true;
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("Second")));
			TestFalse(TEXT("Open"), Notifications->IsOpen(TEXT("a")));
		});

		It(TEXT("shows nothing for an empty message, with pop-ups off, or while the user can see the panel"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			FShowNotificationRequest Empty = MakeRequest(TEXT("empty"));
			Empty.Message = TEXT("  ");
			Notifications->Show(Empty, RecordConfirm(TEXT("ConfirmEmpty")));
			TestFalse(TEXT("EmptyMessage"), Notifications->IsOpen(TEXT("empty")));
			{
				TGuardValue<bool> PopupsOff(GetMutableDefault<UAIAssistantNotificationSettings>()->bShowPopups, false);
				Notifications->Show(MakeRequest(TEXT("off")), RecordConfirm(TEXT("ConfirmOff")));
				TestFalse(TEXT("PopupsOff"), Notifications->IsOpen(TEXT("off")));
			}
			bPanelVisible = true;
			Notifications->Show(MakeRequest(TEXT("visible")), RecordConfirm(TEXT("ConfirmVisible")));
			TestFalse(TEXT("PanelVisible"), Notifications->IsOpen(TEXT("visible")));
		});

		It(TEXT("closes every pop-up without running their actions"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("ConfirmA")));
			Notifications->Show(MakeRequest(TEXT("b")), RecordConfirm(TEXT("ConfirmB")));
			if (!TestTrue(TEXT("Opened"), Notifications->IsOpen(TEXT("a")) && Notifications->IsOpen(TEXT("b"))))
			{
				return;
			}
			Notifications->CloseAll();
			TestFalse(TEXT("AOpen"), Notifications->IsOpen(TEXT("a")));
			TestFalse(TEXT("BOpen"), Notifications->IsOpen(TEXT("b")));
			Notifications->Confirm(TEXT("a"));
			TestEqual(TEXT("NumCalls"), Calls.Num(), 0);
		});

		It(TEXT("closes open pop-ups without their actions once the user can see the panel"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("ConfirmA")));
			Notifications->CloseIfPanelVisible();
			if (!TestTrue(TEXT("OpenWhileHidden"), Notifications->IsOpen(TEXT("a"))))
			{
				return;
			}
			bPanelVisible = true;
			Notifications->CloseIfPanelVisible();
			TestFalse(TEXT("Open"), Notifications->IsOpen(TEXT("a")));
			TestEqual(TEXT("NumCalls"), Calls.Num(), 0);
		});

		It(TEXT("keeps the pop-ups open while the cursor is over one, so its click completes"), [this]() -> void
		{
			if (!CanUseSlate())
			{
				return;
			}
			Notifications->Show(MakeRequest(TEXT("a")), RecordConfirm(TEXT("ConfirmA")));
			if (!TestTrue(TEXT("Opened"), Notifications->IsOpen(TEXT("a"))))
			{
				return;
			}
			bPanelVisible = true;
			bCursorOverPopups = true;
			Notifications->CloseIfPanelVisible();
			if (!TestTrue(TEXT("OpenUnderCursor"), Notifications->IsOpen(TEXT("a"))))
			{
				return;
			}
			Notifications->Confirm(TEXT("a"));
			TestEqual(TEXT("Calls"), Calls, TArray<FString>{TEXT("ShowPanel"), TEXT("ConfirmA")});
		});
	}
}

#endif  // WITH_DEV_AUTOMATION_TESTS
