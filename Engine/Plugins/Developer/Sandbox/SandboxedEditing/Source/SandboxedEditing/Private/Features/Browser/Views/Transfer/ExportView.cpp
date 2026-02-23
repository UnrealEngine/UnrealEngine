// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExportView.h"

#include "DesktopPlatformModule.h"
#include "Features/Browser/ViewModels/SandboxControlsViewModel.h"
#include "Features/Browser/ViewModels/Transfer/ExportWorkflowResult.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "FExportView"

namespace UE::SandboxedEditing
{
FExportView::FExportView(const TSharedRef<FSandboxControlsViewModel>& InViewModel)
	: ViewModel(InViewModel)
{
	ViewModel->OnExportWorkflowStarted().AddRaw(this, &FExportView::OnExportWorkflowStarted);
}

FExportView::~FExportView()
{
	// This cleanup should not matter effectively, the point is to follow proper RAII out of principle.
	ViewModel->OnExportWorkflowStarted().RemoveAll(this);
	
	if (FExportWorkflow* Workflow = ViewModel->GetCurrentExportWorkflow())
	{
		Workflow->OnExportEnded().RemoveAll(this);
	}
}

namespace ExportViewDetail
{
static TOptional<FString> AskUserForExportPath(FExportWorkflow& InWorkflow)
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!ensure(DesktopPlatform))
	{
		return {};
	}
	
	const EExportPathType ExportType = InWorkflow.GetExportType();
	static_assert(static_cast<int32>(EExportPathType::Count) == 2, "Update this logic.");
	
	if (ExportType == EExportPathType::Zip)
	{
		TArray<FString> SelectedFileNames;
		const bool bSuccess = DesktopPlatform->SaveFileDialog(
			FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
			LOCTEXT("ExportSandbox", "Export Sandbox").ToString(),
			InWorkflow.GetDefaultExportDirectory(),
			InWorkflow.GetDefaultSandboxFileName(),
			TEXT("*.zip"),
			EFileDialogFlags::None,
			SelectedFileNames
			);
		return bSuccess && SelectedFileNames.Num() == 1 ? SelectedFileNames[0] : TOptional<FString>();
	}
	
	FString SelectedDirectory;
	const bool bSuccess = DesktopPlatform->OpenDirectoryDialog(
		FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
		LOCTEXT("ExportSandboxes", "Export Sandboxes").ToString(),
		InWorkflow.GetDefaultExportDirectory(),
		SelectedDirectory
		); 
	return bSuccess? SelectedDirectory : TOptional<FString>();
}
}

void FExportView::OnExportWorkflowStarted(FExportWorkflow& InWorkflow)
{
	InWorkflow.OnExportEnded().AddRaw(this, &FExportView::OnExportEnded);
	
	if (const TOptional<FString> ExportPath = ExportViewDetail::AskUserForExportPath(InWorkflow))
	{
		InWorkflow.SetExportPath(*ExportPath);
		InWorkflow.TryExportOrCancel();
	}
	else
	{
		InWorkflow.Cancel();
	}
}

namespace ExportViewDetail
{
constexpr float FadeOutTime = 4.f;

static void ShowSuccess(TConstArrayView<FString> InExportedSandboxes, const FString& InExportPath)
{
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	const bool bOnlyOne = InExportedSandboxes.Num() == 1;
	const FText Title = bOnlyOne 
		? FText::Format(
			LOCTEXT("Success.SingleFmt", "Exported {0}"),
			FText::AsCultureInvariant(SandboxModel::GetSandboxName(InExportedSandboxes[0]).Get(TEXT("sandbox")))
			)
		: FText::Format(LOCTEXT("Success.MultipleFmt", "Exported {0} {0}|plural(one=sandbox,other=sandboxes)"), InExportedSandboxes.Num());
	
	FNotificationInfo NotificationInfo(Title);
	NotificationInfo.SubText = bOnlyOne 
		? FText::Format(LOCTEXT("Success.SingleSubtextFmt", "Exported to {0}"), FText::AsCultureInvariant(InExportPath)) 
		: FText::GetEmpty();
	NotificationInfo.ExpireDuration = FadeOutTime;
	NotificationInfo.FadeOutDuration = FadeOutTime;
	NotificationManager.AddNotification(NotificationInfo)->SetCompletionState(SNotificationItem::CS_Success);
}

static void ShowWithErrors(const FExportWorkflowResult& InResult, int32 InNumExported)
{
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	FNotificationInfo NotificationInfo(LOCTEXT("WithErrors.Title", "Exported with errors"));
	NotificationInfo.SubText = FText::Format(
		LOCTEXT("WithErrors.SubtextFmt", "Exported {0} {0}|plural(one=sandbox,other=sandboxes).\nFailed to export {1}{1}|plural(one=sandbox,other=sandboxes)"), 
		InNumExported - InResult.SandboxesWithErrors.Num(),
		InResult.SandboxesWithErrors.Num()
		);
	NotificationInfo.ExpireDuration = FadeOutTime;
	NotificationInfo.FadeOutDuration = FadeOutTime;
	NotificationManager.AddNotification(NotificationInfo)->SetCompletionState(SNotificationItem::CS_Fail);
}

static void ShowCancel()
{
	FSlateNotificationManager& NotificationManager = FSlateNotificationManager::Get();
	FNotificationInfo NotificationInfo(LOCTEXT("Cancelled", "Cancelled sandbox export"));
	NotificationInfo.ExpireDuration = FadeOutTime;
	NotificationInfo.FadeOutDuration = FadeOutTime;
	NotificationManager.AddNotification(NotificationInfo);
}
}

void FExportView::OnExportEnded(const FExportWorkflowResult& InResult)
{
	const FExportWorkflow* Workflow = ViewModel->GetCurrentExportWorkflow();
	check(Workflow);
	
	static_assert(static_cast<int32>(EExportWorkflowResult::Count) == 3, "Update this switch");
	switch (InResult.ExportResult)
	{
	case EExportWorkflowResult::Success: ExportViewDetail::ShowSuccess(Workflow->GetExportedSandboxRootPaths(), Workflow->GetExportPath()); break;
	case EExportWorkflowResult::SomeErrors: ExportViewDetail::ShowWithErrors(InResult, Workflow->GetExportedSandboxRootPaths().Num()); break;
	case EExportWorkflowResult::Cancelled: ExportViewDetail::ShowCancel(); break;
	default: break;
	}
}
}

#undef LOCTEXT_NAMESPACE
