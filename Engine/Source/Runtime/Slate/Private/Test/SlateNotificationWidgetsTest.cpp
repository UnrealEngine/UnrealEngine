// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

// The check runs in a latent command, and ADD_LATENT_AUTOMATION_COMMAND compiles to nothing without WITH_AUTOMATION_TESTS.
#if WITH_AUTOMATION_WORKER && WITH_AUTOMATION_TESTS

#include "Framework/Notifications/NotificationManager.h"
#include "SlateWidgetTestHelpers.h"
#include "Widgets/Notifications/SNotificationList.h"

// Tests for the widgets of Widgets/Notifications: each one drives a notification widget into an edge case that used to crash or misbehave,
// and checks that it now behaves sensibly.

/**
 * SNotificationItem::Update (core ticker) kept using its members after FadeoutComplete() made the owning list drop its last reference.
 * Without a memory checker the use-after-free does not crash reliably, so this mainly exercises the path.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateNotificationsNotificationListFadeoutReleaseTest, "Slate.Notifications.NotificationList.ItemReleasedByFadeoutDuringUpdate", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateNotificationsNotificationListFadeoutReleaseTest::RunTest(const FString& Parameters)
{
	if (!FSlateNotificationManager::Get().AreNotificationsAllowed())
	{
		AddWarning(TEXT("Skipped: notifications are not allowed in this process."));
		return true;
	}

	TSharedRef<SNotificationList> List = SNew(SNotificationList);
	FNotificationInfo Info(FText::FromString(TEXT("Slate.Notifications.NotificationList test")));
	Info.FadeInDuration = 0.0f;
	Info.ExpireDuration = 0.0f;
	Info.FadeOutDuration = 0.0f;
	Info.bFireAndForget = true;

	TWeakPtr<SNotificationItem> WeakItem;
	{
		TSharedRef<SNotificationItem> Item = List->AddNotification(Info);
		WeakItem = Item;
		Item->Fadeout();
	}

	// The list keeps the most recent notification alive (LastNotification), so add a newer one: the faded out item's
	// last reference is then the list slot that FadeoutComplete removes from inside SNotificationItem::Update.
	FNotificationInfo NewerInfo(FText::FromString(TEXT("Slate.Notifications.NotificationList newer notification")));
	NewerInfo.ExpireDuration = 60.0f;
	TSharedRef<SNotificationItem> NewerItem = List->AddNotification(NewerInfo);

	const double StartTime = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, List, WeakItem, StartTime]()
	{
		// The core ticker runs SNotificationItem::Update between latent commands.
		if (WeakItem.IsValid() && FPlatformTime::Seconds() - StartTime < 10.0)
		{
			return false;
		}
		TestFalse(TEXT("The list released the notification after its fade out completed"), WeakItem.IsValid());
		return true;
	}));
	return true;
}

#endif // WITH_AUTOMATION_WORKER && WITH_AUTOMATION_TESTS
