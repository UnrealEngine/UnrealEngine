// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactInstallFlow.h"

#include "ArtifactConsentWindow.h"
#include "ArtifactInstallToast.h"
#include "ArtifactInstaller.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "ArtifactInstallFlow"

namespace UE::ArtifactInstaller::UI::Private
{
namespace
{
bool IsConsentState(EArtifactInstallState InState)
{
	return InState == EArtifactInstallState::AwaitingDownloadConfirmation
		|| InState == EArtifactInstallState::AwaitingAgreements;
}
}

class FInstallFlowState : public TSharedFromThis<FInstallFlowState>
{
public:
	using EResult = FArtifactInstallFlow::EResult;

	explicit FInstallFlowState(FArtifactInstallFlow::FOnComplete InOnComplete)
		: OnComplete(MoveTemp(InOnComplete))
	{
	}

	void Start(FArtifactInstallOptions InInstallOptions, const FArtifactInstallFlowOptions& InFlowOptions)
	{
		FlowOptions = InFlowOptions;
		SelfKeepAlive = AsShared();

		const TWeakPtr<FInstallFlowState> WeakFlow = AsShared();
		Request = FArtifactInstaller::Get().CreateRequest(MoveTemp(InInstallOptions),
			[WeakFlow](const FArtifactInstallStatus& InStatus)
			{
				if (const TSharedPtr<FInstallFlowState> Flow = WeakFlow.Pin())
				{
					Flow->OnStateUpdate(InStatus);
				}
			},
			[WeakFlow](bool bInSuccess, const FText& InError)
			{
				if (const TSharedPtr<FInstallFlowState> Flow = WeakFlow.Pin())
				{
					Flow->Finish(bInSuccess ? EResult::Ready : EResult::Failed, InError);
				}
			});

		CancelledHandle = Request->OnCancelled().AddLambda([WeakFlow]()
		{
			if (const TSharedPtr<FInstallFlowState> Flow = WeakFlow.Pin())
			{
				Flow->Finish(EResult::Cancelled, FText::GetEmpty());
			}
		});

		if (!FArtifactInstaller::Get().HasActiveRequest())
		{
			if (FArtifactInstallToast* Toast = GetGlobalArtifactInstallToast())
			{
				Toast->SetReviewAction(Request.ToSharedRef(), [WeakFlow]()
				{
					if (const TSharedPtr<FInstallFlowState> Flow = WeakFlow.Pin())
					{
						Flow->FocusOrOpenConsentWindow();
					}
				});
			}
		}

		Request->Start();
		if (IsPending() && Request->GetStatus().State == EArtifactInstallState::Cancelled)
		{
			Finish(EResult::Cancelled, FText::GetEmpty());
		}
	}

	bool IsPending() const { return !bFinished; }

	void Cancel()
	{
		check(IsInGameThread());
		if (!IsPending()) { return; }
		bFinished = true;
		OnComplete = nullptr;
		CloseConsentWindow();
		TSharedPtr<FArtifactInstallRequest> LocalRequest = MoveTemp(Request);
		TSharedPtr<FInstallFlowState> LocalKeepAlive = MoveTemp(SelfKeepAlive);
		if (LocalRequest)
		{
			LocalRequest->Cancel();
			if (FArtifactInstallToast* Toast = GetGlobalArtifactInstallToast())
			{
				Toast->ClearReviewAction(LocalRequest.ToSharedRef());
			}
		}
	}

private:
	void FocusOrOpenConsentWindow()
	{
		if (!IsPending() || !Request || !IsConsentState(Request->GetStatus().State))
		{
			return;
		}
		if (TSharedPtr<SWindow> PinnedWindow = Window.Pin())
		{
			// Defer past the toast button's mouse-up handling so the parent editor window does not immediately
			// reclaim z-order/focus over the consent window.
			TWeakPtr<SWindow> WeakWindow = PinnedWindow;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakWindow](float)
			{
				if (TSharedPtr<SWindow> TargetWindow = WeakWindow.Pin())
				{
					if (TargetWindow->IsWindowMinimized())
					{
						TargetWindow->Restore();
					}
					TargetWindow->ShowWindow();
					TargetWindow->HACK_ForceToFront();
					TargetWindow->FlashWindow();
					if (FSlateApplication::IsInitialized())
					{
						FSlateApplication::Get().SetKeyboardFocus(TargetWindow, EFocusCause::SetDirectly);
					}
				}
				return false;
			}));
			return;
		}
		OpenConsentWindow();
	}

	void OpenConsentWindow()
	{
		if (!IsPending() || !Request || Window.IsValid())
		{
			return;
		}

		const TSharedPtr<SWindow> NewWindow = FArtifactConsentWindow::Show(Request.ToSharedRef(), FlowOptions);
		if (!NewWindow)
		{
			const FText Error = LOCTEXT("WindowUnavailable", "The consent window could not be opened.");
			const FArtifactInstallOptions OptionsCopy = Request->GetOptions();
			if (CancelledHandle.IsValid())
			{
				Request->OnCancelled().Remove(CancelledHandle);
				CancelledHandle.Reset();
			}
			// Cancel first so HasActiveRequest() is false if the caller retries synchronously inside OnComplete.
			Request->Cancel();
			if (FArtifactInstallToast* Toast = GetGlobalArtifactInstallToast())
			{
				Toast->ShowFailure(OptionsCopy, Error);
			}
			Finish(EResult::Failed, Error);
			return;
		}

		Window = NewWindow;
		const TWeakPtr<FInstallFlowState> WeakFlow = AsShared();
		// Clear Window before SetOnWindowClosed triggers Request->Cancel(), so Finish() never re-entrantly destroys the same window.
		NewWindow->GetOnWindowClosedEvent().AddLambda([WeakFlow](const TSharedRef<SWindow>&)
		{
			if (const TSharedPtr<FInstallFlowState> Flow = WeakFlow.Pin())
			{
				Flow->Window.Reset();
				if (Flow->IsPending() && Flow->Request && IsConsentState(Flow->Request->GetStatus().State))
				{
					Flow->Request->Cancel();
					Flow->Finish(EResult::Cancelled, FText::GetEmpty());
				}
			}
		});
	}

	void CloseConsentWindow()
	{
		TSharedPtr<SWindow> PinnedWindow = Window.Pin();
		Window.Reset();
		FArtifactConsentWindow::Close(PinnedWindow);
	}

	void ClearToastReview()
	{
		if (Request)
		{
			if (FArtifactInstallToast* Toast = GetGlobalArtifactInstallToast())
			{
				Toast->ClearReviewAction(Request.ToSharedRef());
			}
		}
	}

	void OnStateUpdate(const FArtifactInstallStatus& InStatus)
	{
		if (!IsPending())
		{
			return;
		}

		if (InStatus.State == EArtifactInstallState::ReadyToDownload)
		{
			CloseConsentWindow();
			if (Request)
			{
				Request->StartDownload();
			}
			return;
		}

		if (IsConsentState(InStatus.State))
		{
			if (!Window.IsValid())
			{
				OpenConsentWindow();
			}
		}
		else if (Window.IsValid())
		{
			// Consent is no longer active (Acquiring, Checking, Failed, Ready); close the consent window.
			CloseConsentWindow();
		}
	}

	void Finish(EResult InResult, const FText& InError)
	{
		if (!IsPending()) { return; }
		bFinished = true;
		ClearToastReview();
		CloseConsentWindow();
		Request.Reset();

		FArtifactInstallFlow::FOnComplete Completion = MoveTemp(OnComplete);
		TSharedPtr<FInstallFlowState> LocalKeepAlive = MoveTemp(SelfKeepAlive);
		if (Completion) { Completion(InResult, InError); }
	}

	FArtifactInstallFlowOptions FlowOptions;
	FArtifactInstallFlow::FOnComplete OnComplete;
	TSharedPtr<FArtifactInstallRequest> Request;
	TSharedPtr<FInstallFlowState> SelfKeepAlive;
	TWeakPtr<SWindow> Window;
	FDelegateHandle CancelledHandle;
	bool bFinished = false;
};
} // namespace UE::ArtifactInstaller::UI::Private

FArtifactInstallFlow::FCancel FArtifactInstallFlow::Start(FArtifactInstallOptions InInstallOptions,
	const FArtifactInstallFlowOptions& InFlowOptions, FOnComplete InOnComplete)
{
	check(IsInGameThread());
	using UE::ArtifactInstaller::UI::Private::FInstallFlowState;
	const TSharedRef<FInstallFlowState> Flow = MakeShared<FInstallFlowState>(MoveTemp(InOnComplete));
	Flow->Start(MoveTemp(InInstallOptions), InFlowOptions);
	if (!Flow->IsPending()) { return {}; }

	return [WeakFlow = TWeakPtr<FInstallFlowState>(Flow)]
	{
		if (const TSharedPtr<FInstallFlowState> PinnedFlow = WeakFlow.Pin())
		{
			PinnedFlow->Cancel();
		}
	};
}

#undef LOCTEXT_NAMESPACE
