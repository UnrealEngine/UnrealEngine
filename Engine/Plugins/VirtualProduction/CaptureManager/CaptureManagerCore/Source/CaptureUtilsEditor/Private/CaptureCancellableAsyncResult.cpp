// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureCancellableAsyncResult.h"

#include "Async/Async.h"
#include "Misc/App.h"
#include "Misc/CoreMisc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CaptureCancellableAsyncResult)

#define LOCTEXT_NAMESPACE "CaptureCancellableAsyncResult"

void UCaptureCancellableAsyncResult::Cancel()
{
	bCancelRequested = true;
}

float UCaptureCancellableAsyncResult::GetProgress() const
{
	return Progress->Get();
}

bool UCaptureCancellableAsyncResult::ShouldCancel() const
{
	return bCancelRequested || IsCanceled();
}

void UCaptureCancellableAsyncResult::Start()
{
	check(IsInGameThread());

	if (!bRooted)
	{
		AddToRoot();
		bRooted = true;
	}
}

void UCaptureCancellableAsyncResult::Finish()
{
	if (!IsInGameThread())
	{
		// Still rooted until this runs, so the raw capture is safe.
		AsyncTask(ENamedThreads::GameThread, [this]()
		{
			Finish();
		});
		return;
	}

	if (bRooted)
	{
		bRooted = false;
		RemoveFromRoot();
	}
}

TSharedPtr<FCaptureProgressNotifier> UCaptureCancellableAsyncResult::OpenProgressToast(
	const FText& InTitle,
	const FCaptureProgressNotifier::FFormatConfig& InFormatConfig)
{
	check(IsInGameThread());

	if (IsRunningCommandlet() || FApp::IsUnattended())
	{
		return nullptr;
	}

	FCaptureProgressNotifier::FButtonInfo CancelButton;
	CancelButton.Text = LOCTEXT("Cancel", "Cancel");
	CancelButton.Delegate = FSimpleDelegate::CreateWeakLambda(this, [this]()
	{
		Cancel();
	});

	return FCaptureProgressNotifier::Attach(InTitle, MoveTemp(CancelButton), InFormatConfig);
}

#undef LOCTEXT_NAMESPACE
