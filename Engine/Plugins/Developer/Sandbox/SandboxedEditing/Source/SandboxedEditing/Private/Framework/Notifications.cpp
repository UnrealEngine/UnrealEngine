// Copyright Epic Games, Inc. All Rights Reserved.

#include "Notifications.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "SandboxedEditing.Notifications"

namespace UE::SandboxedEditing
{
void ShowCreatedSandbox(const FString& InSandboxName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	FNotificationInfo Args(
		FText::Format(LOCTEXT("JoinedFmt", "Joined sandbox {0}"), FText::FromString(InSandboxName))
		);
	Args.bFireAndForget = true;
	Args.ExpireDuration = 2.f;
	
	NotificationManager.AddNotification(Args);
}

void ShowLoadedSandbox(const FString& InSandboxName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	FNotificationInfo Args(
		FText::Format(LOCTEXT("LoadedFmt", "Loaded sandbox {0}"), FText::FromString(InSandboxName))
		);
	Args.bFireAndForget = true;
	Args.ExpireDuration = 2.f;
	
	NotificationManager.AddNotification(Args);
}

void ShowFailedToLoadSandbox(const FString& InSandboxName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	FNotificationInfo Args(
		FText::Format(LOCTEXT("FailedToLoadFmt.Title", "Failed to load sandbox {0}"), FText::FromString(InSandboxName))
		);
	Args.bFireAndForget = true;
	Args.ExpireDuration = 2.f;
	
	const TSharedPtr<SNotificationItem> Item = NotificationManager.AddNotification(Args);
	Item->SetCompletionState(SNotificationItem::CS_Fail);
	Item->SetSubText(LOCTEXT("FailedToLoadFmt.Description", "See log for more info."));
}

void ShowLeftSandbox(const FString& InSandboxName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	FNotificationInfo Args(
		FText::Format(LOCTEXT("LeftFmt", "Left sandbox {0}"), FText::FromString(InSandboxName))
		);
	Args.bFireAndForget = true;
	Args.ExpireDuration = 2.f;
	
	NotificationManager.AddNotification(Args);
}
}

#undef LOCTEXT_NAMESPACE