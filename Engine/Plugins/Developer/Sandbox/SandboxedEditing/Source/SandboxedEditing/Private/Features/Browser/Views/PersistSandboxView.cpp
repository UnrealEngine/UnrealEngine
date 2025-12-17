// Copyright Epic Games, Inc. All Rights Reserved.

#include "PersistSandboxView.h"

#include "Features/Browser/ViewModels/Persist/PersistOperationViewModel.h"
#include "Features/Browser/ViewModels/Persist/PersistSandboxViewModel.h"
#include "Features/Browser/Widgets/Sandboxed/SPersistOperationWidget.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "FPersistSandboxView"

namespace UE::SandboxedEditing
{
FPersistSandboxView::FPersistSandboxView(const TSharedRef<FPersistSandboxViewModel>& InPersistViewModel)
	: PersistViewModel(InPersistViewModel)
{
	PersistViewModel->OnStartPersistWorkflow().AddRaw(this, &FPersistSandboxView::ShowPersistWorkflow);
}

FPersistSandboxView::~FPersistSandboxView()
{
	PersistViewModel->OnStartPersistWorkflow().RemoveAll(this);
}

void FPersistSandboxView::ShowPersistWorkflow(FPersistSandboxWorkflow& InWorkflow)
{
	const TSharedRef<SWindow> NewWindow = SNew(SWindow)
		.Title(LOCTEXT("PersistSubmitWindowTitle", "Persist Sandbox"))
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(FVector2D(600, 600))
		.SupportsMaximize(true)
		.SupportsMinimize(false);
	
	const TSharedRef<FPersistOperationViewModel> ViewModel = MakeShared<FPersistOperationViewModel>(InWorkflow);
	NewWindow->SetContent(
		SNew(SPersistOperationWidget, ViewModel)
	);
	
	InWorkflow.OnWorkflowEnded().AddLambda([WeakWindow = NewWindow.ToWeakPtr()]
	{
		const TSharedPtr<SWindow> WindowPin = WeakWindow.Pin();
		WindowPin->RequestDestroyWindow();
	});
	FSlateApplication::Get().AddModalWindow(NewWindow, nullptr);
	
	// If the user just closed the window, treat it as cancelling the workflow.
	// The workflow may be destroyed as the window may have confirmed the persist operation.
	if (FPersistSandboxWorkflow* Workflow = PersistViewModel->GetPersistWorkflow())
	{
		Workflow->CancelPersist();
	}
}
}

#undef LOCTEXT_NAMESPACE