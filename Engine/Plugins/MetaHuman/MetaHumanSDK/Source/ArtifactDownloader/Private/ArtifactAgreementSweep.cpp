// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactAgreementSweep.h"

#include "Misc/AssertionMacros.h"

#include "ArtifactDownloaderLog.h"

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
		End(FArtifactAgreementSweepResult(MakeValue(MoveTemp(State))));
		return;
	}
	if (Service.IsAnonymous())
	{
		// Check and accept need a token. The text call gives the current version.
		Service.FetchAgreement(AgreementIds[Index], FOnArtifactAgreement::CreateSP(this, &FArtifactAgreementSweep::HandleText));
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
	if (IsAcceptedByCaller(Id, CurrentVersion))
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

	const FArtifactAgreement& Agreement = Result.GetValue();
	if (Service.IsAnonymous() && IsAcceptedByCaller(Agreement.Id, Agreement.Version))
	{
		// The text is not needed again.
		FArtifactAgreement& Accepted = State.AcceptedByCaller.AddDefaulted_GetRef();
		Accepted.Id = Agreement.Id;
		Accepted.Version = Agreement.Version;
		Note(Agreement.Version, TEXT("accepted by the caller"));
	}
	else
	{
		State.Missing.Add(Agreement);
		Note(Agreement.Version, TEXT("not accepted"));
	}
	++Index;
	CheckNext();
}

bool FArtifactAgreementSweep::IsAcceptedByCaller(const FString& Id, const int32 Version) const
{
	return CallerAccepted.ContainsByPredicate(
	    [&Id, Version](const FArtifactAgreement& Accepted)
	    {
		    return Accepted.Id == Id && Accepted.Version == Version;
	    }
	);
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
		    LogArtifactDownloader,
		    Log,
		    "Request %ls: agreement check stopped at %d of %d: %ls.",
		    *IdText,
		    Index + 1,
		    AgreementIds.Num(),
		    *Result.GetError().Detail
		);
	}
	else
	{
		// An agreement still to accept is normal: the caller asks the user.
		UE_LOGF(LogArtifactDownloader, Log, "Request %ls: agreement check: %ls.", *IdText, *Notes);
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
