// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerIngestAsyncResult.h"

#include "CaptureData.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Utils/MetaHumanToolsetNotifier.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CaptureManagerIngestAsyncResult)

#define LOCTEXT_NAMESPACE "CaptureManagerIngestAsyncResult"

namespace UE::CaptureManager::Private
{
	static FText GetIngestToastTitle(ECaptureManagerIngestType InIngestType)
	{
		switch (InIngestType)
		{
			case ECaptureManagerIngestType::MonoVideo:
				return LOCTEXT("IngestTitleMonoVideo", "Ingesting mono video");
			case ECaptureManagerIngestType::StereoVideo:
				return LOCTEXT("IngestTitleStereoVideo", "Ingesting stereo video");
			case ECaptureManagerIngestType::LiveLinkFace:
				return LOCTEXT("IngestTitleLiveLinkFace", "Ingesting Live Link Face take");
			case ECaptureManagerIngestType::TakeArchive:
				return LOCTEXT("IngestTitleTakeArchive", "Ingesting take archive");
			case ECaptureManagerIngestType::Calibration:
			default:
				return LOCTEXT("IngestTitleGeneric", "Ingesting capture data");
		}
	}

	static FText GetIngestToastTitle(ECaptureManagerIngestType InIngestType, const FText& InSourceName)
	{
		const FText TypeTitle = GetIngestToastTitle(InIngestType);
		if (InSourceName.IsEmpty())
		{
			return TypeTitle;
		}

		// Arguments are inserted verbatim, so a source name containing braces is never parsed as format syntax.
		return FText::Format(LOCTEXT("IngestTitleWithSource", "{0}: {1}"), TypeTitle, InSourceName);
	}
}

void UCaptureManagerIngestAsyncResult::Start(
	ECaptureManagerIngestType IngestType,
	const FText& SourceName,
	FCaptureManagerIngestSuccess& OutSuccessDelegate,
	FCaptureManagerIngestFailed& OutFailureDelegate)
{
	ExpectedIngestType = IngestType;

	OutSuccessDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UCaptureManagerIngestAsyncResult, OnIngestSuccess));
	OutFailureDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UCaptureManagerIngestAsyncResult, OnIngestFailure));

	// The blueprint library holds the delegates (and thus only a weak intent to call back); nothing
	// else keeps this object alive across the async gap, so root ourselves until a callback fires.
	AddToRoot();
	bRooted = true;

	FMetaHumanToolsetNotifier::FFormatConfig FormatConfig;
	FormatConfig.StartingSubText = LOCTEXT("IngestStarting", "Ingesting...");
	FormatConfig.ProgressFormat = LOCTEXT("IngestConversionProgress", "Converting media {0}%");
	FormatConfig.ElapsedFormat = LOCTEXT("IngestElapsed", "Finished in {1}s.");
	FormatConfig.AbandonedText = LOCTEXT("IngestAbandoned", "Ingest ended without reporting a result.");

	// CreateUObject binds weakly, so the toast does not keep this result alive.
	FMetaHumanToolsetNotifier::FButtonInfo CancelButton;
	CancelButton.Text = LOCTEXT("IngestCancel", "Cancel");
	CancelButton.Delegate = FSimpleDelegate::CreateUObject(this, &UCaptureManagerIngestAsyncResult::RequestCancel);

	Notifier = FMetaHumanToolsetNotifier::Attach(
		UE::CaptureManager::Private::GetIngestToastTitle(IngestType, SourceName), MoveTemp(CancelButton), FormatConfig);

	Notifier->UpdateProgress(0.0f);
}

FCaptureManagerIngestConversionProgress UCaptureManagerIngestAsyncResult::MakeConversionProgressCallback() const
{
	check(IsInGameThread());

	struct FProgressState
	{
		FCriticalSection Lock;
		double Highest = 0.0;
	};

	TWeakPtr<FMetaHumanToolsetNotifier> WeakNotifier = Notifier;
	TSharedRef<FProgressState> State = MakeShared<FProgressState>();

	return FCaptureManagerIngestConversionProgress::CreateLambda([WeakNotifier = MoveTemp(WeakNotifier), State](double InProgress)
	{
		// Converter workers report concurrently and out of order. Filtering and delivery share one lock
		// so a stale lower value can never be delivered after a higher one.
		FScopeLock ScopeLock(&State->Lock);
		if (InProgress <= State->Highest)
		{
			return;
		}
		State->Highest = InProgress;

		// The notifier drops progress after Finish, so a report racing with completion is harmless.
		if (TSharedPtr<FMetaHumanToolsetNotifier> PinnedNotifier = WeakNotifier.Pin())
		{
			PinnedNotifier->UpdateProgress(static_cast<float>(InProgress * 100.0));
		}
	});
}

void UCaptureManagerIngestAsyncResult::RequestCancel()
{
	if (!bRooted || IngestId == INDEX_NONE)
	{
		return;
	}

	// A false return means the ingest already finished and its outcome is on its way; wait for it.
	UCaptureManagerIngestBlueprintLibrary::CancelIngest(IngestId);
}

void UCaptureManagerIngestAsyncResult::SettleNotifier(bool bInSucceeded, const FText& InMessage)
{
	TSharedPtr<FMetaHumanToolsetNotifier> SettlingNotifier = MoveTemp(Notifier);
	if (!SettlingNotifier)
	{
		return;
	}

	if (bInSucceeded)
	{
		SettlingNotifier->FinishSuccess(InMessage);
	}
	else
	{
		SettlingNotifier->FinishFailure(InMessage);
	}
}

void UCaptureManagerIngestAsyncResult::OnIngestSuccess(
	int32 InIngestId, ECaptureManagerIngestType InIngestType, UFootageCaptureData* FootageCaptureData)
{
	// First completion wins: ignore a callback for an unrelated ingest type, or a second callback
	// after this result already completed (bRooted is cleared by Finish on first completion).
	if (!bRooted || InIngestType != ExpectedIngestType)
	{
		return;
	}

	if (FootageCaptureData)
	{
		SettleNotifier(true, FText::Format(LOCTEXT("IngestSucceeded", "Ingested {0}"), FText::FromString(FootageCaptureData->GetName())));

		FCaptureManagerTakeIngestResult Result;
		Result.CaptureDataAssetPath = FSoftObjectPath(FootageCaptureData);
		SetValue(MoveTemp(Result));
	}
	else
	{
		// Defensive: the success path should always carry an asset.
		SettleNotifier(false, LOCTEXT("IngestNoAsset", "Ingest reported success but produced no asset"));
		SetError(TEXT("Ingest reported success but produced no FootageCaptureData asset."));
	}
	Finish();
}

void UCaptureManagerIngestAsyncResult::OnIngestFailure(
	int32 InIngestId, ECaptureManagerIngestType InIngestType, FText ErrorMessage)
{
	// First completion wins (see OnIngestSuccess).
	if (!bRooted || InIngestType != ExpectedIngestType)
	{
		return;
	}

	SettleNotifier(false, ErrorMessage);
	SetError(ErrorMessage.ToString());
	Finish();
}

void UCaptureManagerIngestAsyncResult::Finish()
{
	if (bRooted)
	{
		bRooted = false;
		RemoveFromRoot();
	}
}

#undef LOCTEXT_NAMESPACE
