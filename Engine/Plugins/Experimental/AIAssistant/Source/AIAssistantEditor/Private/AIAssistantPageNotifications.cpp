// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantPageNotifications.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "AIAssistantNotificationSettings.h"

#define LOCTEXT_NAMESPACE "AIAssistantPageNotifications"

namespace UE::AIAssistant
{
	namespace
	{
		// The page writes the text, so a long message cannot cover the editor.
		constexpr int32 MaxMessageLength = 300;
		constexpr int32 MaxConfirmLabelLength = 40;
	}

	FPageNotifications::FPageNotifications(
		TFunction<bool()> InIsPanelVisible, TFunction<void()> InShowPanel,
		TFunction<bool(const SNotificationItem&)> InIsUnderCursor)
		: IsPanelVisible(MoveTemp(InIsPanelVisible))
		, ShowPanel(MoveTemp(InShowPanel))
		, IsUnderCursor(MoveTemp(InIsUnderCursor))
	{
		if (!IsUnderCursor)
		{
			IsUnderCursor = [](const SNotificationItem& Item) -> bool
			{
				return FSlateApplication::IsInitialized()
					&& Item.GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
			};
		}
	}

	FPageNotifications::~FPageNotifications()
	{
		CloseAll();
	}

	void FPageNotifications::Show(const FShowNotificationRequest& Request, TFunction<void()> OnConfirm)
	{
		// A pop-up that closed on its own leaves its entry.
		for (auto It = OpenNotifications.CreateIterator(); It; ++It)
		{
			if (!It.Value().Item.IsValid())
			{
				It.RemoveCurrent();
			}
		}
		const FString Message = Request.Message.TrimStartAndEnd();
		// The panel check searches every window, so it runs last.
		if (Message.IsEmpty() || !GetDefault<UAIAssistantNotificationSettings>()->bShowPopups
			|| !FSlateApplication::IsInitialized() || !FSlateNotificationManager::Get().AreNotificationsAllowed()
			|| (IsPanelVisible && IsPanelVisible()))
		{
			// A request that does not show still closes the open pop-up with its ID.
			Close(Request.Id);
			return;
		}
		const FText Text = FText::FromString(Message.Left(MaxMessageLength));
		const FString ConfirmLabel = Request.ConfirmLabel.TrimStartAndEnd().Left(MaxConfirmLabelLength);
		if (FOpenNotification* const Open = OpenNotifications.Find(Request.Id))
		{
			// The open pop-up changes in place, so it neither flickers nor moves in the stack.
			if (Open->ConfirmLabel == ConfirmLabel && Open->AutoCloseSeconds == Request.AutoCloseSeconds)
			{
				Open->Item.Pin()->SetText(Text);
				Open->OnConfirm = MoveTemp(OnConfirm);
				return;
			}
			Close(Request.Id);
		}
		FNotificationInfo Info(Text);
		Info.bFireAndForget = Request.AutoCloseSeconds > 0.0;
		if (Info.bFireAndForget)
		{
			Info.ExpireDuration = static_cast<float>(Request.AutoCloseSeconds);
		}
		Info.FadeOutDuration = 0.25f;
		if (!ConfirmLabel.IsEmpty())
		{
			Info.ButtonDetails.Emplace(
				FText::FromString(ConfirmLabel), FText::GetEmpty(),
				FSimpleDelegate::CreateSP(AsShared(), &FPageNotifications::Confirm, Request.Id), SNotificationItem::CS_Pending);
		}
		Info.ButtonDetails.Emplace(
			LOCTEXT("DismissPageNotification", "Dismiss"), FText::GetEmpty(),
			FSimpleDelegate::CreateSP(AsShared(), &FPageNotifications::Close, Request.Id), SNotificationItem::CS_Pending);

		const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info);
		if (!Item.IsValid())
		{
			return;
		}
		Item->SetCompletionState(SNotificationItem::CS_Pending);
		OpenNotifications.Add(Request.Id, FOpenNotification{Item, MoveTemp(OnConfirm), ConfirmLabel, Request.AutoCloseSeconds});
	}

	void FPageNotifications::Confirm(FString Id)
	{
		FOpenNotification* const Open = OpenNotifications.Find(Id);
		if (!Open)
		{
			return;
		}
		const TFunction<void()> OnConfirm = MoveTemp(Open->OnConfirm);
		// The panel comes forward, and no pop-up shows while it is visible.
		CloseAll();
		// The page acts in the panel, such as by opening a conversation, so the user sees the result.
		if (ShowPanel)
		{
			ShowPanel();
		}
		if (OnConfirm)
		{
			OnConfirm();
		}
	}

	void FPageNotifications::CloseAll()
	{
		TArray<FString> Ids;
		OpenNotifications.GetKeys(Ids);
		for (const FString& Id : Ids)
		{
			Close(Id);
		}
	}

	void FPageNotifications::CloseIfPanelVisible()
	{
		// The panel check searches every window, so it runs only while a pop-up is open.
		if (OpenNotifications.IsEmpty() || !IsPanelVisible || !IsPanelVisible())
		{
			return;
		}
		// Pressing a pop-up's button can activate the editor, which shows the panel before the click completes.
		for (const TPair<FString, FOpenNotification>& Open : OpenNotifications)
		{
			const TSharedPtr<SNotificationItem> Item = Open.Value.Item.Pin();
			if (Item.IsValid() && IsUnderCursor(*Item))
			{
				return;
			}
		}
		CloseAll();
	}

	bool FPageNotifications::IsOpen(const FString& Id) const
	{
		return FindItem(Id).IsValid();
	}

	TSharedPtr<SNotificationItem> FPageNotifications::FindItem(const FString& Id) const
	{
		const FOpenNotification* Open = OpenNotifications.Find(Id);
		return Open ? Open->Item.Pin() : nullptr;
	}

	void FPageNotifications::Close(FString Id)
	{
		FOpenNotification Closed;
		if (!OpenNotifications.RemoveAndCopyValue(Id, Closed))
		{
			return;
		}
		if (const TSharedPtr<SNotificationItem> Item = Closed.Item.Pin())
		{
			Item->SetCompletionState(SNotificationItem::CS_None);
			// ExpireAndFadeout would first wait out the auto-close time.
			Item->Fadeout();
		}
	}
}

#undef LOCTEXT_NAMESPACE
