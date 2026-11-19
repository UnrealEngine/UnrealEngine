// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactAgreementSweep.h"

#include "Misc/AssertionMacros.h"

#include "ArtifactDownloadManagerLog.h"

FArtifactAgreementSweep::FArtifactAgreementSweep(
    FArtifactService& InService,
    const FGuid& InRequestId,
    const TArray<FString>& InAgreementIds,
    const TArray<FArtifactAgreement>& InCallerAccepted,
    TFunction<void(FArtifactAgreementSweepResult&&)> InOnDone
)
    : Service(InService)
    , RequestId(InRequestId)
    , AgreementIds(InAgreementIds)
    , CallerAccepted(InCallerAccepted)
    , OnDone(MoveTemp(InOnDone))
{
}

FArtifactAgreementSweep::~FArtifactAgreementSweep()
{
	Cancel();
}

TSharedRef<FArtifactAgreementSweep> FArtifactAgreementSweep::Start(
    FArtifactService& Service,
    const FGuid& RequestId,
    const TArray<FString>& AgreementIds,
    const TArray<FArtifactAgreement>& CallerAccepted,
    TFunction<void(FArtifactAgreementSweepResult&&)> OnDone
)
{
	// With no agreements the caller skips the sweep.
	check(!AgreementIds.IsEmpty());

	const TSharedRef<FArtifactAgreementSweep> Sweep =
	    MakeShareable(new FArtifactAgreementSweep(Service, RequestId, AgreementIds, CallerAccepted, MoveTemp(OnDone)));

	Sweep->CheckNext();
	return Sweep;
}

void FArtifactAgreementSweep::Cancel()
{
	bOver = true;
	OnDone = nullptr;
}

void FArtifactAgreementSweep::CheckNext()
{
	if (!AgreementIds.IsValidIndex(Index))
	{
		End(FArtifactAgreementSweepResult(MakeValue(MoveTemp(Missing))));
		return;
	}
	Service.CheckAgreement(AgreementIds[Index], FOnArtifactAgreementCheck::CreateSP(this, &FArtifactAgreementSweep::HandleCheck));
}

void FArtifactAgreementSweep::HandleCheck(const FArtifactAgreementCheckResult& Result)
{
	if (bOver)
	{
		return;
	}
	if (Result.HasError())
	{
		End(FArtifactAgreementSweepResult(MakeError(Result.GetError())));
		return;
	}

	const FArtifactAgreementCheck& Check = Result.GetValue();
	const FString& Id = AgreementIds[Index];
	CurrentVersion = Check.Version;

	if (Check.bAccepted)
	{
		Note(CurrentVersion, TEXT("accepted"));
		++Index;
		CheckNext();
		return;
	}

	// The caller's accept counts only for the version the service has now.
	const bool bCallerAccepted = CallerAccepted.ContainsByPredicate(
	    [&Id, &Check](const FArtifactAgreement& Accepted)
	    {
		    return Accepted.Id == Id && Accepted.Version == Check.Version;
	    }
	);
	if (bCallerAccepted)
	{
		Service.AcceptAgreement(Id, CurrentVersion, FOnArtifactAgreementAccept::CreateSP(this, &FArtifactAgreementSweep::HandleAccept));
	}
	else
	{
		Service.FetchAgreement(Id, FOnArtifactAgreement::CreateSP(this, &FArtifactAgreementSweep::HandleText));
	}
}

void FArtifactAgreementSweep::HandleAccept(const FArtifactAgreementAcceptResult& Result)
{
	if (bOver)
	{
		return;
	}
	if (Result.HasError())
	{
		End(FArtifactAgreementSweepResult(MakeError(Result.GetError())));
		return;
	}

	Note(CurrentVersion, TEXT("accepted for the caller"));
	++Index;
	CheckNext();
}

void FArtifactAgreementSweep::HandleText(const FArtifactAgreementResult& Result)
{
	if (bOver)
	{
		return;
	}
	if (Result.HasError())
	{
		End(FArtifactAgreementSweepResult(MakeError(Result.GetError())));
		return;
	}

	Missing.Add(Result.GetValue());
	Note(Result.GetValue().Version, TEXT("not accepted"));
	++Index;
	CheckNext();
}

void FArtifactAgreementSweep::Note(const int32 Version, const TCHAR* How)
{
	if (!Notes.IsEmpty())
	{
		Notes += TEXT(", ");
	}
	Notes += FString::Printf(TEXT("'%s' version %d %s"), *AgreementIds[Index], Version, How);
}

void FArtifactAgreementSweep::End(FArtifactAgreementSweepResult&& Result)
{
	bOver = true;

	const FString IdText = RequestId.ToString(EGuidFormats::DigitsWithHyphensLower);
	if (Result.HasError())
	{
		// The service client has logged the refusal.
		UE_LOGF(
		    LogArtifactDownloadManager,
		    Log,
		    "Request %ls: agreement check stopped at %d of %d: %ls.",
		    *IdText,
		    Index + 1,
		    AgreementIds.Num(),
		    *Result.GetError().Detail
		);
	}
	else if (!Result.GetValue().IsEmpty())
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "Request %ls: agreement check: %ls.", *IdText, *Notes);
	}
	else
	{
		UE_LOGF(LogArtifactDownloadManager, Log, "Request %ls: agreement check: %ls.", *IdText, *Notes);
	}

	// The callback may drop the sweep.
	const TSharedRef<FArtifactAgreementSweep> Pin = AsShared();
	TFunction<void(FArtifactAgreementSweepResult&&)> Done = MoveTemp(OnDone);
	OnDone = nullptr;
	if (Done)
	{
		Done(MoveTemp(Result));
	}
}
