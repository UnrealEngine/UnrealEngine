// Copyright Epic Games, Inc. All Rights Reserved.

#include "LeaveWithDirtyPackagesNotificationView.h"

#include "Features/Browser/ViewModels/Active/LeaveSandboxViewModel.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "FNotificationView"

namespace UE::SandboxedEditing
{
FLeaveWithDirtyPackagesNotificationView::FLeaveWithDirtyPackagesNotificationView(const TSharedRef<FLeaveSandboxViewModel>& InLeaveViewModel)
	: LeaveViewModel(InLeaveViewModel)
{
	LeaveViewModel->OnCreateLeaveWithDirtyPackageWorkflow().AddRaw(this, &FLeaveWithDirtyPackagesNotificationView::ShowNotification);
}

FLeaveWithDirtyPackagesNotificationView::~FLeaveWithDirtyPackagesNotificationView()
{
	LeaveViewModel->OnCreateLeaveWithDirtyPackageWorkflow().RemoveAll(this);
	
	if (FLeaveWithDirtyPackagesWorkflow* Workflow = LeaveViewModel->GetLeaveWithDirtyPackageWorkflow())
	{
		Workflow->OnWorkflowEnded().Remove(HandleWorkflowEndHandle);
	}
}

void FLeaveWithDirtyPackagesNotificationView::ShowNotification(FLeaveWithDirtyPackagesWorkflow& InWorkflow)
{
	HideNotification();
	HandleWorkflowEndHandle = InWorkflow.OnWorkflowEnded().AddLambda([this](auto){ HideNotification(); });
	
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	
	FNotificationInfo NotificationInfo(LOCTEXT("Unsaved.Title", "In-memory changes"));
	NotificationInfo.SubText = LOCTEXT("Unsaved.SubText", "You must either save or discard unsaved assets before leaving.");
	NotificationInfo.bFireAndForget = false;
	NotificationInfo.ButtonDetails = 
	{
		FNotificationButtonInfo(
			LOCTEXT("Unsaved.SaveAll.Title", "Save all"),
			LOCTEXT("Unsaved.SaveAll.ToolTip", "Save all unsaved assets"),
			FSimpleDelegate::CreateRaw(this, &FLeaveWithDirtyPackagesNotificationView::HandleSaveAll),
			SNotificationItem::CS_None
			),
		FNotificationButtonInfo(
			LOCTEXT("Unsaved.DiscardAll.Title", "Discard"),
			LOCTEXT("Unsaved.DiscardAll.ToolTip", "Discard all unsaved assets"),
			FSimpleDelegate::CreateRaw(this, &FLeaveWithDirtyPackagesNotificationView::HandleRevert),
			SNotificationItem::CS_None
			),
		FNotificationButtonInfo(
			LOCTEXT("Unsaved.Cancel.Title", "Cancel"),
			LOCTEXT("Unsaved.Cancel.ToolTip", "Does not leave the sandbox"),
			FSimpleDelegate::CreateLambda([this]{ HideNotification(); }),
			SNotificationItem::CS_None
			)
	};
	Notification = NotificationManager.AddNotification(NotificationInfo);
}

void FLeaveWithDirtyPackagesNotificationView::HandleSaveAll() const
{
	if (FLeaveWithDirtyPackagesWorkflow* Workflow = LeaveViewModel->GetLeaveWithDirtyPackageWorkflow())
	{
		Workflow->SaveDirtyPackages();
	}
}

void FLeaveWithDirtyPackagesNotificationView::HandleRevert() const
{
	if (FLeaveWithDirtyPackagesWorkflow* Workflow = LeaveViewModel->GetLeaveWithDirtyPackageWorkflow())
	{
		Workflow->RevertDirtyPackages();
	}
}

void FLeaveWithDirtyPackagesNotificationView::HandleCancel() const
{
	if (FLeaveWithDirtyPackagesWorkflow* Workflow = LeaveViewModel->GetLeaveWithDirtyPackageWorkflow())
	{
		Workflow->Cancel();
	}
}

void FLeaveWithDirtyPackagesNotificationView::HideNotification()
{
	if (Notification)
	{
		Notification->ExpireAndFadeout();
		Notification.Reset();
	}
}
}

#undef LOCTEXT_NAMESPACE