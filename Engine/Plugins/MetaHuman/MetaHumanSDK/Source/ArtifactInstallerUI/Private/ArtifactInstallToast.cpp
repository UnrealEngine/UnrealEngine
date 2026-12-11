// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactInstallToast.h"

#include "ArtifactInstaller.h"
#include "Brushes/SlateColorBrush.h"
#include "CoreGlobals.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Internationalization.h"
#include "Misc/App.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/INotificationWidget.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ArtifactInstallToast"

namespace UE::ArtifactInstaller::UI::Private
{
namespace
{
constexpr double ToastUpdateIntervalSeconds = 0.1;
constexpr float ToastWidth = 360.0f;
constexpr float SuccessExpireSeconds = 4.0f;
constexpr float FailureExpireSeconds = 6.0f;
constexpr float CancelExpireSeconds = 2.0f;

FText DisplayNameOrDefault(const FArtifactInstallOptions& InOptions)
{
	return InOptions.DisplayName.IsEmpty() ? LOCTEXT("DefaultDisplayName", "artifacts") : InOptions.DisplayName;
}

FText FormatCheckingTitle(const FArtifactInstallOptions& InOptions)
{
	return FText::Format(LOCTEXT("CheckingTitle", "Checking {0}..."), DisplayNameOrDefault(InOptions));
}

FText FormatCheckingSubText(const FArtifactInstallStatus& InStatus)
{
	const int32 TotalFiles = InStatus.FilesToDownload.Num();
	if (TotalFiles > 0)
	{
		return FText::Format(LOCTEXT("CheckingFiles", "Checking file {0} of {1}..."),
			FText::AsNumber(FMath::Min(InStatus.CheckedFiles + 1, TotalFiles)),
			FText::AsNumber(TotalFiles));
	}
	return InStatus.StatusMessage;
}

TOptional<float> ComputeCheckingProgress(const FArtifactInstallStatus& InStatus)
{
	const int32 TotalFiles = InStatus.FilesToDownload.Num();
	if (TotalFiles <= 0 || InStatus.CheckedFiles <= 0)
	{
		return {};
	}
	return FMath::Clamp(static_cast<float>(InStatus.CheckedFiles) / static_cast<float>(TotalFiles), 0.0f, 1.0f);
}

FText FormatAwaitingConfirmationTitle(const FArtifactInstallOptions& InOptions)
{
	return FText::Format(LOCTEXT("AwaitingConfirmationTitle", "Awaiting confirmation for {0}"), DisplayNameOrDefault(InOptions));
}

FText FormatAwaitingConfirmationSubText(const FArtifactInstallStatus& InStatus)
{
	if (InStatus.State == EArtifactInstallState::AwaitingAgreements)
	{
		return LOCTEXT("AwaitingAgreementsSubText", "Review and accept the required license agreements to continue.");
	}
	return LOCTEXT("AwaitingConfirmationSubText", "Review the disk space requirements to continue.");
}

FText FormatInstallingTitle(const FArtifactInstallOptions& InOptions, EArtifactInstallState InState)
{
	const FText Name = DisplayNameOrDefault(InOptions);
	if (InState == EArtifactInstallState::Registering)
	{
		return FText::Format(LOCTEXT("RegisteringTitle", "Preparing {0}"), Name);
	}
	return FText::Format(LOCTEXT("DownloadingTitle", "Downloading {0}"), Name);
}

FText FormatInstallingSubText(const FArtifactInstallStatus& InStatus)
{
	if (InStatus.State == EArtifactInstallState::Registering)
	{
		return LOCTEXT("RegisteringSubText", "Verifying and registering installed files...");
	}

	int32 CompletedFiles = 0;
	double BytesPerSecond = 0.0;
	for (const FArtifactInstallFileStatus& File : InStatus.FilesToDownload)
	{
		if (File.bComplete) { ++CompletedFiles; }
		if (File.State == EArtifactDownloaderState::Downloading) { BytesPerSecond += File.BytesPerSecond; }
	}

	const FText ProgressText = FText::Format(LOCTEXT("DownloadProgress", "{0} / {1} | {2} / {3} files"),
		UE::ArtifactInstaller::FormatByteSize(static_cast<uint64>(FMath::Max<int64>(0, InStatus.CompletedBytes))),
		InStatus.bSizeKnown ? UE::ArtifactInstaller::FormatByteSize(static_cast<uint64>(FMath::Max<int64>(0, InStatus.TotalBytes))) : LOCTEXT("UnknownSize", "unknown"),
		FText::AsNumber(CompletedFiles),
		FText::AsNumber(InStatus.FilesToDownload.Num()));

	if (BytesPerSecond >= 1.0 && BytesPerSecond < static_cast<double>(MAX_uint64))
	{
		return FText::Format(LOCTEXT("DownloadProgressWithSpeed", "{0} | {1}/s"),
			ProgressText, UE::ArtifactInstaller::FormatByteSize(static_cast<uint64>(BytesPerSecond)));
	}
	return ProgressText;
}

TOptional<float> ComputeInstallingProgress(const FArtifactInstallStatus& InStatus)
{
	if (InStatus.State == EArtifactInstallState::Registering)
	{
		return {};
	}
	if (!InStatus.bSizeKnown || InStatus.TotalBytes <= 0)
	{
		return {};
	}
	const double Fraction = static_cast<double>(InStatus.CompletedBytes) / static_cast<double>(InStatus.TotalBytes);
	return static_cast<float>(FMath::Clamp(Fraction, 0.0, 1.0));
}
}

class FArtifactInstallToastWidget final : public INotificationWidget
{
public:
	FArtifactInstallToastWidget(const FText& InTitle, const FText& InSubText, TOptional<float> InProgress,
		bool bInShowProgressBar, bool bInShowReview, TFunction<void()> InOnReview, TFunction<void()> InOnCancel)
		: OnReview(MoveTemp(InOnReview))
		, OnCancel(MoveTemp(InOnCancel))
	{
		Widget = SNew(SBox)
			.Padding(FMargin(2.0f))
			.MinDesiredWidth(ToastWidth)
			.MaxDesiredWidth(ToastWidth)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SAssignNew(TitleText, STextBlock)
						.Font(FAppStyle::Get().GetFontStyle(TEXT("NotificationList.FontBold")))
						.AutoWrapText(true)
						.Text(InTitle)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(8.0f, 0.0f, 0.0f, 0.0f)
					.VAlign(VAlign_Center)
					[
						SAssignNew(ReviewButton, SButton)
						.Text(LOCTEXT("Review", "Review"))
						.Visibility(bInShowReview ? EVisibility::Visible : EVisibility::Collapsed)
						.OnClicked_Lambda([this]() -> FReply
						{
							if (OnReview)
							{
								OnReview();
							}
							return FReply::Handled();
						})
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					.VAlign(VAlign_Center)
					[
						SAssignNew(CancelButton, SButton)
						.Text(LOCTEXT("Cancel", "Cancel"))
						.Visibility(OnCancel ? EVisibility::Visible : EVisibility::Collapsed)
						.OnClicked_Lambda([this]() -> FReply
						{
							if (TFunction<void()> Callback = MoveTemp(OnCancel))
							{
								Callback();
							}
							return FReply::Handled();
						})
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 4.0f, 0.0f, 0.0f)
				[
					SAssignNew(SubText, STextBlock)
					.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>(TEXT("NotificationList.WidgetText")))
					.WrapTextAt(ToastWidth)
					.Text(InSubText)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 6.0f, 0.0f, 0.0f)
				[
					SAssignNew(ProgressBarBox, SBox)
					.HeightOverride(6.0f)
					.Visibility(bInShowProgressBar ? EVisibility::Visible : EVisibility::Collapsed)
					[
						SAssignNew(ProgressBar, SProgressBar)
						.Percent(InProgress)
					]
				]
			];
	}

	void Update(const FText& InTitle, const FText& InSubText, TOptional<float> InProgress, bool bInShowProgressBar, bool bInShowReview)
	{
		if (TitleText) { TitleText->SetText(InTitle); }
		if (SubText) { SubText->SetText(InSubText); }
		if (ProgressBarBox) { ProgressBarBox->SetVisibility(bInShowProgressBar ? EVisibility::Visible : EVisibility::Collapsed); }
		if (ProgressBar) { ProgressBar->SetPercent(InProgress); }
		if (ReviewButton) { ReviewButton->SetVisibility(bInShowReview && OnReview ? EVisibility::Visible : EVisibility::Collapsed); }
	}

	void SetReviewHandler(TFunction<void()> InOnReview, bool bInShowReview)
	{
		OnReview = MoveTemp(InOnReview);
		if (ReviewButton) { ReviewButton->SetVisibility(bInShowReview && OnReview ? EVisibility::Visible : EVisibility::Collapsed); }
	}

	void DetachActions()
	{
		OnReview = nullptr;
		OnCancel = nullptr;
		if (ReviewButton) { ReviewButton->SetVisibility(EVisibility::Collapsed); }
		if (CancelButton) { CancelButton->SetVisibility(EVisibility::Collapsed); }
	}

	virtual void OnSetCompletionState(SNotificationItem::ECompletionState InState) override
	{
		if (InState != SNotificationItem::CS_Pending)
		{
			DetachActions();
		}
		if (InState == SNotificationItem::CS_Success)
		{
			if (ProgressBarBox) { ProgressBarBox->SetVisibility(EVisibility::Visible); }
			if (ProgressBar)
			{
				FProgressBarStyle CompletedStyle = FAppStyle::Get().GetWidgetStyle<FProgressBarStyle>(TEXT("ProgressBar"));
				CompletedStyle.SetEnableFillAnimation(false);
				CompletedStyle.SetFillImage(FSlateColorBrush(FStyleColors::PrimaryHover));
				ProgressBar->SetStyle(&CompletedStyle);
				ProgressBar->SetPercent(1.0f);
			}
		}
		else if (InState == SNotificationItem::CS_Fail || InState == SNotificationItem::CS_None)
		{
			if (ProgressBarBox) { ProgressBarBox->SetVisibility(EVisibility::Collapsed); }
		}
	}

	virtual TSharedRef<SWidget> AsWidget() override
	{
		return Widget.ToSharedRef();
	}

private:
	TFunction<void()> OnReview;
	TFunction<void()> OnCancel;
	TSharedPtr<SWidget> Widget;
	TSharedPtr<STextBlock> TitleText;
	TSharedPtr<STextBlock> SubText;
	TSharedPtr<SButton> ReviewButton;
	TSharedPtr<SButton> CancelButton;
	TSharedPtr<SBox> ProgressBarBox;
	TSharedPtr<SProgressBar> ProgressBar;
};

FArtifactInstallToast::~FArtifactInstallToast()
{
	Shutdown();
}

void FArtifactInstallToast::Shutdown()
{
	ReviewRequestPtr = nullptr;
	ReviewRequest.Reset();
	OnReview = nullptr;
	DismissActiveToast(/*bInImmediate=*/true);
}

void FArtifactInstallToast::ShowFailure(const FArtifactInstallOptions& InOptions, const FText& InError)
{
	check(IsInGameThread());
	if (ActivePhase != EPhase::None && ActiveNotification && ActiveContent)
	{
		const FText Title = FText::Format(LOCTEXT("FlowFailedTitle", "Failed to install {0}"), DisplayNameOrDefault(InOptions));
		SettleActiveToast(false, Title, InError);
		return;
	}
	ShowStandaloneFailureToast(InOptions, InError);
}

void FArtifactInstallToast::SetReviewAction(const TSharedRef<FArtifactInstallRequest>& InRequest, TFunction<void()> InOnReview)
{
	check(IsInGameThread());
	if (ReviewRequest.IsValid() && ReviewRequest.Pin() != InRequest)
	{
		return;
	}
	ReviewRequestPtr = &InRequest.Get();
	ReviewRequest = InRequest;
	OnReview = MoveTemp(InOnReview);
	if (ActiveContent && TrackedRequest.Pin() == InRequest)
	{
		ActiveContent->SetReviewHandler(OnReview, ActivePhase == EPhase::AwaitingConfirmation);
	}
}

void FArtifactInstallToast::ClearReviewAction(const TSharedRef<FArtifactInstallRequest>& InRequest)
{
	check(IsInGameThread());
	if (ReviewRequestPtr == &InRequest.Get() || !ReviewRequest.IsValid())
	{
		ReviewRequestPtr = nullptr;
		ReviewRequest.Reset();
		OnReview = nullptr;
		if (ActiveContent && TrackedRequest.Pin() == InRequest)
		{
			ActiveContent->SetReviewHandler({}, false);
		}
	}
}

bool FArtifactInstallToast::CanShowNotification() const
{
	return FSlateApplication::IsInitialized()
		&& !IsRunningCommandlet()
		&& !FApp::IsUnattended()
		&& !IsEngineExitRequested()
		&& FSlateNotificationManager::Get().AreNotificationsAllowed();
}

void FArtifactInstallToast::OpenToast(const TSharedRef<FArtifactInstallRequest>& InRequest, EPhase InPhase,
	const FText& InTitle, const FText& InSubText, TOptional<float> InProgress, bool bInShowProgressBar, bool bInShowReview)
{
	if (!CanShowNotification())
	{
		return;
	}

	DismissActiveToast();

	TWeakPtr<FArtifactInstallRequest> WeakRequest = InRequest;
	TFunction<void()> ReviewCallback = (ReviewRequest.Pin() == InRequest) ? OnReview : TFunction<void()>();
	TSharedRef<FArtifactInstallToastWidget> Content = MakeShared<FArtifactInstallToastWidget>(
		InTitle, InSubText, InProgress, bInShowProgressBar, bInShowReview && static_cast<bool>(ReviewCallback),
		MoveTemp(ReviewCallback),
		[WeakRequest]()
		{
			if (TSharedPtr<FArtifactInstallRequest> Pinned = WeakRequest.Pin())
			{
				Pinned->Cancel();
			}
		});

	FNotificationInfo Info(Content);
	Info.bFireAndForget = false;
	Info.bUseThrobber = false;
	Info.bUseSuccessFailIcons = false;
	Info.WidthOverride = ToastWidth;

	TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
	if (!Notification)
	{
		return;
	}

	Notification->SetCompletionState(SNotificationItem::CS_Pending);
	TrackedRequestPtr = &InRequest.Get();
	TrackedRequest = InRequest;
	ActivePhase = InPhase;
	ActiveContent = Content;
	ActiveNotification = MoveTemp(Notification);
	LastUpdateSeconds = FPlatformTime::Seconds();
}

void FArtifactInstallToast::DismissActiveToast(bool bInImmediate)
{
	if (ActiveContent)
	{
		ActiveContent->DetachActions();
		ActiveContent.Reset();
	}
	if (ActiveNotification)
	{
		ActiveNotification->SetExpireDuration(0.0f);
		ActiveNotification->SetFadeOutDuration(bInImmediate ? 0.0f : 0.25f);
		ActiveNotification->SetCompletionState(SNotificationItem::CS_None);
		ActiveNotification->ExpireAndFadeout();
		ActiveNotification.Reset();
	}
	TrackedRequestPtr = nullptr;
	TrackedRequest.Reset();
	ActivePhase = EPhase::None;
	LastUpdateSeconds = 0.0;
}

void FArtifactInstallToast::SettleActiveToast(bool bInSuccess, const FText& InTitle, const FText& InSubText)
{
	if (!ActiveNotification || !ActiveContent)
	{
		DismissActiveToast();
		return;
	}

	ActiveContent->Update(InTitle, InSubText, bInSuccess ? TOptional<float>(1.0f) : TOptional<float>(), bInSuccess, false);
	ActiveNotification->SetExpireDuration(bInSuccess ? SuccessExpireSeconds : FailureExpireSeconds);
	ActiveNotification->SetFadeOutDuration(0.5f);
	ActiveNotification->SetCompletionState(bInSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	ActiveNotification->ExpireAndFadeout();

	ActiveContent.Reset();
	ActiveNotification.Reset();
	TrackedRequestPtr = nullptr;
	TrackedRequest.Reset();
	ActivePhase = EPhase::None;
	LastUpdateSeconds = 0.0;
}

void FArtifactInstallToast::ShowStandaloneFailureToast(const FArtifactInstallOptions& InOptions, const FText& InError)
{
	if (!CanShowNotification())
	{
		return;
	}

	const FText Title = FText::Format(LOCTEXT("GenericFailedTitle", "Failed to install {0}"), DisplayNameOrDefault(InOptions));
	TSharedRef<FArtifactInstallToastWidget> Content = MakeShared<FArtifactInstallToastWidget>(
		Title, InError, TOptional<float>(), /*bInShowProgressBar=*/false, /*bInShowReview=*/false,
		TFunction<void()>(), TFunction<void()>());

	FNotificationInfo Info(Content);
	Info.bFireAndForget = false;
	Info.bUseThrobber = false;
	Info.bUseSuccessFailIcons = false;
	Info.WidthOverride = ToastWidth;

	if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Notification->SetExpireDuration(FailureExpireSeconds);
		Notification->SetFadeOutDuration(0.5f);
		Notification->SetCompletionState(SNotificationItem::CS_Fail);
		Notification->ExpireAndFadeout();
	}
}

void FArtifactInstallToast::OnRequestStarted(const TSharedRef<FArtifactInstallRequest>& InRequest)
{
	check(IsInGameThread());
	if (TrackedRequest.IsValid() && TrackedRequest.Pin() != InRequest)
	{
		DismissActiveToast();
	}
}

void FArtifactInstallToast::OnRequestStatusChanged(const TSharedRef<FArtifactInstallRequest>& InRequest, const FArtifactInstallStatus& InStatus)
{
	check(IsInGameThread());

	const FArtifactInstallOptions& Options = InRequest->GetOptions();
	const bool bHasReviewAction = ReviewRequest.Pin() == InRequest && static_cast<bool>(OnReview);

	switch (InStatus.State)
	{
	case EArtifactInstallState::Checking:
		// Only open the toast once missing files are identified and online lookup begins.
		if (InStatus.FilesToDownload.IsEmpty())
		{
			return;
		}
		if (!ActiveContent || TrackedRequest.Pin() != InRequest)
		{
			OpenToast(InRequest, EPhase::Checking, FormatCheckingTitle(Options), FormatCheckingSubText(InStatus),
				ComputeCheckingProgress(InStatus), /*bInShowProgressBar=*/true, /*bInShowReview=*/false);
		}
		else
		{
			ActivePhase = EPhase::Checking;
			ActiveContent->Update(FormatCheckingTitle(Options), FormatCheckingSubText(InStatus),
				ComputeCheckingProgress(InStatus), /*bInShowProgressBar=*/true, /*bInShowReview=*/false);
			LastUpdateSeconds = FPlatformTime::Seconds();
		}
		return;

	case EArtifactInstallState::AwaitingDownloadConfirmation:
	case EArtifactInstallState::AwaitingAgreements:
		if (!bHasReviewAction)
		{
			// Non-interactive callers (CLI/MCP) either advance synchronously to Acquiring or cancel to finish a Check.
			// Track the phase without flashing an interactive prompt so a check cancel dismisses silently.
			if (TrackedRequest.Pin() == InRequest)
			{
				ActivePhase = EPhase::AwaitingConfirmation;
			}
			return;
		}
		if (!ActiveContent || TrackedRequest.Pin() != InRequest)
		{
			OpenToast(InRequest, EPhase::AwaitingConfirmation, FormatAwaitingConfirmationTitle(Options),
				FormatAwaitingConfirmationSubText(InStatus), TOptional<float>(), /*bInShowProgressBar=*/true, /*bInShowReview=*/true);
		}
		else
		{
			ActivePhase = EPhase::AwaitingConfirmation;
			ActiveContent->Update(FormatAwaitingConfirmationTitle(Options), FormatAwaitingConfirmationSubText(InStatus),
				TOptional<float>(), /*bInShowProgressBar=*/true, /*bInShowReview=*/true);
			LastUpdateSeconds = FPlatformTime::Seconds();
		}
		return;

	case EArtifactInstallState::ReadyToDownload:
		return;

	case EArtifactInstallState::Acquiring:
	case EArtifactInstallState::Registering:
		if (!ActiveContent || TrackedRequest.Pin() != InRequest)
		{
			OpenToast(InRequest, EPhase::Installing, FormatInstallingTitle(Options, InStatus.State),
				FormatInstallingSubText(InStatus), ComputeInstallingProgress(InStatus), /*bInShowProgressBar=*/true, /*bInShowReview=*/false);
		}
		else
		{
			const bool bPhaseChanged = ActivePhase != EPhase::Installing;
			const double Now = FPlatformTime::Seconds();
			if (bPhaseChanged || InStatus.State == EArtifactInstallState::Registering || (Now - LastUpdateSeconds) >= ToastUpdateIntervalSeconds)
			{
				ActivePhase = EPhase::Installing;
				ActiveContent->Update(FormatInstallingTitle(Options, InStatus.State), FormatInstallingSubText(InStatus),
					ComputeInstallingProgress(InStatus), /*bInShowProgressBar=*/true, /*bInShowReview=*/false);
				LastUpdateSeconds = Now;
			}
		}
		return;

	case EArtifactInstallState::Ready:
		if (ActivePhase == EPhase::Installing && TrackedRequest.Pin() == InRequest)
		{
			const FText Title = FText::Format(LOCTEXT("ReadyTitle", "Downloaded {0}"), DisplayNameOrDefault(Options));
			const FText SubText = LOCTEXT("ReadySubText", "All required files are ready to use.");
			SettleActiveToast(true, Title, SubText);
		}
		else if (TrackedRequest.Pin() == InRequest)
		{
			DismissActiveToast();
		}
		return;

	case EArtifactInstallState::Failed:
		if (ActivePhase != EPhase::None && TrackedRequest.Pin() == InRequest)
		{
			const FText Title = ActivePhase == EPhase::Checking
				? FText::Format(LOCTEXT("CheckFailedTitle", "Failed to check {0}"), DisplayNameOrDefault(Options))
				: FText::Format(LOCTEXT("DownloadFailedTitle", "Failed to download {0}"), DisplayNameOrDefault(Options));
			SettleActiveToast(false, Title, InStatus.FailureMessage);
		}
		else
		{
			ShowStandaloneFailureToast(Options, InStatus.FailureMessage);
		}
		return;

	case EArtifactInstallState::Cancelled:
		OnRequestCanceled(*InRequest);
		return;
	}
}

void FArtifactInstallToast::OnRequestCanceled(const FArtifactInstallRequest& InRequest)
{
	check(IsInGameThread());
	if (TrackedRequestPtr != &InRequest)
	{
		return;
	}

	if (!ActiveNotification || !ActiveContent)
	{
		DismissActiveToast();
		return;
	}

	// Non-interactive check commands cancel right after checking completes; dismiss cleanly instead of showing a cancel failure.
	if (ActivePhase == EPhase::AwaitingConfirmation && ReviewRequestPtr != &InRequest)
	{
		DismissActiveToast();
		return;
	}

	const FArtifactInstallOptions& Options = InRequest.GetOptions();
	const FText Title = ActivePhase == EPhase::Checking
		? FText::Format(LOCTEXT("CheckCanceledTitle", "Canceled checking {0}"), DisplayNameOrDefault(Options))
		: FText::Format(LOCTEXT("DownloadCanceledTitle", "Canceled downloading {0}"), DisplayNameOrDefault(Options));
	ActiveContent->Update(Title, FText::GetEmpty(), TOptional<float>(), /*bInShowProgressBar=*/false, /*bInShowReview=*/false);
	ActiveNotification->SetExpireDuration(CancelExpireSeconds);
	ActiveNotification->SetFadeOutDuration(0.5f);
	ActiveNotification->SetCompletionState(SNotificationItem::CS_Fail);
	ActiveNotification->ExpireAndFadeout();

	ActiveContent.Reset();
	ActiveNotification.Reset();
	TrackedRequestPtr = nullptr;
	TrackedRequest.Reset();
	ActivePhase = EPhase::None;
	LastUpdateSeconds = 0.0;
}
}

#undef LOCTEXT_NAMESPACE
