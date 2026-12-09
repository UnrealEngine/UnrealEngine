// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactInstallFlow.h"

#include "ArtifactInstaller.h"
#include "ArtifactInstallWindow.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "ArtifactInstallFlow"

namespace UE::ArtifactInstaller::UI::Private
{
class FInstallFlowState : public TSharedFromThis<FInstallFlowState>
{
public:
	using EResult = FArtifactInstallFlow::EResult;

	explicit FInstallFlowState(FArtifactInstallFlow::FOnComplete InOnComplete)
		: OnComplete(MoveTemp(InOnComplete))
	{
	}

	void Start(FArtifactInstallOptions InstallOptions, const FArtifactInstallWindowOptions& WindowOptions)
	{
		const TWeakPtr<FInstallFlowState> WeakFlow = AsShared();
		Request = FArtifactInstaller::Get().CreateRequest(MoveTemp(InstallOptions),
			[WeakFlow, WindowOptions](const FArtifactInstallStatus& Status)
			{
				if (const TSharedPtr<FInstallFlowState> Flow = WeakFlow.Pin())
				{
					Flow->OnStateUpdate(Status, WindowOptions);
				}
			},
			[WeakFlow](bool bSuccess, const FText& Error)
			{
				if (const TSharedPtr<FInstallFlowState> Flow = WeakFlow.Pin())
				{
					Flow->Finish(bSuccess ? EResult::Ready : EResult::Failed, Error);
				}
			});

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
		Request->Cancel();
		Request.Reset();
		TSharedPtr<SWindow> PinnedWindow = Window.Pin();
		Window.Reset();
		FArtifactInstallWindow::Close(PinnedWindow);
	}

private:
	void OnStateUpdate(const FArtifactInstallStatus& Status, const FArtifactInstallWindowOptions& WindowOptions)
	{
		if (!IsPending() || Window.IsValid() || Status.State != EArtifactInstallState::Checking || Status.FilesToDownload.IsEmpty())
		{
			return;
		}

		const TSharedPtr<SWindow> NewWindow = FArtifactInstallWindow::Show(Request.ToSharedRef(), WindowOptions);
		if (!NewWindow)
		{
			Request->Cancel();
			Finish(EResult::Failed, LOCTEXT("WindowUnavailable", "The installation window could not be opened."));
			return;
		}

		Window = NewWindow;
		// The window keeps the pending flow alive even if the caller discards the cancellation function.
		NewWindow->GetOnWindowClosedEvent().AddLambda([Flow = AsShared()](const TSharedRef<SWindow>&)
		{
			Flow->Window.Reset();
			if (Flow->IsPending())
			{
				Flow->Request->Cancel();
				Flow->Finish(EResult::Cancelled, FText::GetEmpty());
			}
		});
	}

	void Finish(EResult Result, const FText& Error)
	{
		if (!IsPending()) { return; }
		bFinished = true;
		Request.Reset();

		// The window handles its own closing and can still display a failure. Neither delays completion.
		FArtifactInstallFlow::FOnComplete Completion = MoveTemp(OnComplete);
		if (Completion) { Completion(Result, Error); }
	}

	FArtifactInstallFlow::FOnComplete OnComplete;
	TSharedPtr<FArtifactInstallRequest> Request;
	TWeakPtr<SWindow> Window;
	bool bFinished = false;
};
} // namespace UE::ArtifactInstaller::UI::Private

FArtifactInstallFlow::FCancel FArtifactInstallFlow::Start(FArtifactInstallOptions InstallOptions,
	const FArtifactInstallWindowOptions& WindowOptions, FOnComplete OnComplete)
{
	check(IsInGameThread());
	using UE::ArtifactInstaller::UI::Private::FInstallFlowState;
	const TSharedRef<FInstallFlowState> Flow = MakeShared<FInstallFlowState>(MoveTemp(OnComplete));
	Flow->Start(MoveTemp(InstallOptions), WindowOptions);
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
