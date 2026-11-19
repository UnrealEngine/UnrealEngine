// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactDownloadManagerJob.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
#include "UObject/Class.h"

#include "ArtifactDownloadManagerLimits.h"
#include "ArtifactDownloadManagerLog.h"

#define LOCTEXT_NAMESPACE "ArtifactDownloadManagerJob"

namespace UE::ArtifactDownloadManager::JobPrivate
{
/** Least seconds between two byte progress calls. */
constexpr float ProgressIntervalSeconds = 0.25f;

/** Each retry wait is cut by a random share of up to this much. */
constexpr float BackoffJitter = 0.2f;

/** True for a service reply that says the item or version is gone. */
bool IsGone(const FArtifactError& Error)
{
	return Error.Code == EArtifactOutcome::NotFound && (Error.HttpStatus == 404 || Error.HttpStatus == 410);
}
} // namespace UE::ArtifactDownloadManager::JobPrivate

FText UE::ArtifactDownloadManager::MakeOutcomeMessage(const EArtifactOutcome Code, const FString& ServiceMessage, const bool bHostSignedIn)
{
	switch (Code)
	{
	case EArtifactOutcome::Ok:
		return LOCTEXT("Ok", "The file is ready.");
	case EArtifactOutcome::NotSignedIn:
		if (bHostSignedIn)
		{
			// Already signed in at the host.
			return LOCTEXT("NotSignedInExpired", "Your sign-in may have expired. Try again, or sign out and sign in again.");
		}
		return LOCTEXT("NotSignedIn", "Sign in to download this content.");
	case EArtifactOutcome::Refused:
		if (!ServiceMessage.IsEmpty())
		{
			return FText::FromString(ServiceMessage);
		}
		return LOCTEXT("Refused", "This account is not allowed to download this content.");
	case EArtifactOutcome::LicenseRequired:
		return LOCTEXT("LicenseRequired", "Accept the license agreement to download this content.");
	case EArtifactOutcome::NotFound:
		return LOCTEXT("NotFound", "This content or version is not available.");
	case EArtifactOutcome::Offline:
		return LOCTEXT("Offline", "The content service could not be reached. Check the connection and try again.");
	case EArtifactOutcome::NetworkFailed:
		return LOCTEXT("NetworkFailed", "The download kept dropping. Try again to carry on from where it stopped.");
	case EArtifactOutcome::ServiceError:
		return LOCTEXT("ServiceError", "The content service had a problem. Try again later.");
	case EArtifactOutcome::DiskFull:
		return LOCTEXT("DiskFull", "There is not enough disk space for the download.");
	case EArtifactOutcome::TargetNotWritable:
		return LOCTEXT("TargetNotWritable", "The download folder cannot be written to.");
	case EArtifactOutcome::TargetInUse:
		return LOCTEXT("TargetInUse", "The old file is in use. Close what uses it and try again.");
	case EArtifactOutcome::Corrupt:
		return LOCTEXT("Corrupt", "The downloaded file did not match what the service published.");
	default:
		return LOCTEXT("InternalError", "The download failed because of an internal error. The log has the details.");
	}
}

FArtifactDownloadManagerJob::FArtifactDownloadManagerJob(
    const FArtifactGetRequest& InRequest, const FGuid& InRequestId, IArtifactJobOwner& InOwner, FOnArtifactJobDone InOnDone
)
    : Request(InRequest)
    , RequestId(InRequestId)
    , Owner(InOwner)
    , OnDone(MoveTemp(InOnDone))
{
}

FArtifactDownloadManagerJob::~FArtifactDownloadManagerJob()
{
	Shutdown();
}

void FArtifactDownloadManagerJob::ReportQueued()
{
	if (!bStarted && IsActive())
	{
		FireProgress();
	}
}

void FArtifactDownloadManagerJob::Start()
{
	if (bStarted || !IsActive())
	{
		return;
	}

	// A callback may drop the owner's reference.
	const TSharedRef<FArtifactDownloadManagerJob> Pin = AsShared();
	bStarted = true;
	StartTime = FPlatformTime::Seconds();

	// Step 2: read the record. Deletes nothing yet: a folder in the way ends the Get before any network.
	FArtifactResult Cleaned = FArtifactLocalStore::CleanStale(Request.TargetPath, FString());
	if (Cleaned.HasError())
	{
		Finish(Cleaned.GetError());
		return;
	}
	Record = FArtifactLocalStore::ReadTrustedRecord(Request.ItemId, Request.TargetPath);
	UE_LOGF(
	    LogArtifactDownloadManager,
	    Log,
	    "Request %ls: on disk: record %ls, part %ls.",
	    *GetIdText(),
	    Record.IsSet() ? *FString::Printf(TEXT("for version '%s' with a matching size"), *Record->Version) : TEXT("missing or not usable"),
	    FArtifactLocalStore::HasPart(Request.TargetPath, FString()) ? TEXT("found") : TEXT("not found")
	);

	// Step 3: check the item. An exact version already on disk: no sign-in check and no network.
	// A range never equals a version text, so a range always goes on.
	if (Record.IsSet() && Record->Version.Equals(Request.Version, ESearchCase::CaseSensitive))
	{
		Link.Version = Record->Version;
		Link.Size = Record->Size;
		BytesDone = Record->Size;
		FinishOk();
		return;
	}

	// Signed in only. Anonymous callers come after 44.10.
	if (!Owner.IsSignedIn())
	{
		Finish(UE::ArtifactDownloadManager::MakeArtifactError(EArtifactOutcome::NotSignedIn, TEXT("Not signed in")));
		return;
	}
	FArtifactService* const Service = Owner.GetService();
	if (Service == nullptr)
	{
		Finish(UE::ArtifactDownloadManager::MakeArtifactError(EArtifactOutcome::InternalError, TEXT("No service URL")));
		return;
	}

	if (!SetState(EArtifactDownloadManagerState::FetchingLink))
	{
		return;
	}
	Service->FetchItemInfo(Request.ItemId, FOnArtifactItemInfo::CreateSP(this, &FArtifactDownloadManagerJob::HandleItemInfo));
}

void FArtifactDownloadManagerJob::Cancel()
{
	if (!IsActive())
	{
		// Cancel inside the Done progress call: OnDone is dropped.
		bCancelled = true;
		return;
	}

	bCancelled = true;
	StopWork();
	UE_LOGF(LogArtifactDownloadManager, Log, "Request %ls: cancelled in %ls at byte %lld.", *GetIdText(), *UEnum::GetValueAsString(State), BytesDone);
}

void FArtifactDownloadManagerJob::EndNow(const FArtifactError& Error)
{
	Finish(Error);
}

void FArtifactDownloadManagerJob::Shutdown()
{
	Cancel();
	VerifyHandle.CancelAndWait();
}

bool FArtifactDownloadManagerJob::IsFinished() const
{
	return bFinished || bCancelled;
}

const FGuid& FArtifactDownloadManagerJob::GetRequestId() const
{
	return RequestId;
}

const FArtifactGetRequest& FArtifactDownloadManagerJob::GetRequest() const
{
	return Request;
}

bool FArtifactDownloadManagerJob::IsActive() const
{
	return !bFinished && !bCancelled;
}

bool FArtifactDownloadManagerJob::SetState(const EArtifactDownloadManagerState NewState)
{
	UE_LOGF(
	    LogArtifactDownloadManager,
	    Log,
	    "Request %ls: %ls to %ls at byte %lld.",
	    *GetIdText(),
	    *UEnum::GetValueAsString(State),
	    *UEnum::GetValueAsString(NewState),
	    BytesDone
	);
	State = NewState;
	FireProgress();
	return IsActive();
}

void FArtifactDownloadManagerJob::FireProgress()
{
	LastProgressCallTime = FPlatformTime::Seconds();
	if (!Request.OnProgress.IsBound())
	{
		return;
	}

	FArtifactProgress Progress;
	Progress.State = State;
	Progress.BytesDone = BytesDone;
	Progress.BytesTotal = Link.Size;
	Progress.Version = Link.Version;
	Progress.Attempt = Attempt;
	Progress.RetryInSeconds = State == EArtifactDownloadManagerState::WaitingToRetry ? RetryInSeconds : 0.f;

	// The callback may cancel, and the owner may then drop the job.
	const TSharedRef<FArtifactDownloadManagerJob> Pin = AsShared();
	const FOnArtifactProgress Callback = Request.OnProgress;
	Callback.ExecuteIfBound(Progress);
}

void FArtifactDownloadManagerJob::StopWork()
{
	Engine.Cancel();
	VerifyHandle.Cancel();
	if (Sweep.IsValid())
	{
		Sweep->Cancel();
		Sweep.Reset();
	}
	if (RetryTickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(RetryTickerHandle);
		RetryTickerHandle.Reset();
	}
}

void FArtifactDownloadManagerJob::Finish(const FArtifactError& Error)
{
	if (!IsActive())
	{
		return;
	}

	// The callbacks may drop the owner's reference.
	const TSharedRef<FArtifactDownloadManagerJob> Pin = AsShared();

	// Error may live in what StopWork lets go of.
	FArtifactOutcome Outcome;
	Outcome.Code = Error.Code;
	Outcome.Message = UE::ArtifactDownloadManager::MakeOutcomeMessage(Error.Code, Error.ServiceMessage, Owner.IsHostSignedIn());
	Outcome.Detail = Error.Detail;
	Outcome.RequestId = RequestId;
	if (Error.Code == EArtifactOutcome::Ok)
	{
		Outcome.Version = Link.Version;
	}
	else if (Error.Code == EArtifactOutcome::LicenseRequired)
	{
		Outcome.Agreements = Error.Agreements;
	}

	bFinished = true;
	StopWork();

	const double Seconds = StartTime > 0.0 ? FPlatformTime::Seconds() - StartTime : 0.0;
	const FString Line = FString::Printf(
	    TEXT("Request %s: ended %s%s%s, %lld of %lld bytes, %.1f s, %d attempt(s)."),
	    *GetIdText(),
	    *UEnum::GetValueAsString(Outcome.Code),
	    Outcome.Detail.IsEmpty() ? TEXT("") : TEXT(", "),
	    *Outcome.Detail,
	    BytesDone,
	    Link.Size,
	    Seconds,
	    Attempt
	);
	if (Outcome.Code == EArtifactOutcome::Ok)
	{
		UE_LOGF(LogArtifactDownloadManager, Log, "%ls", *Line);
	}
	else
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "%ls", *Line);
	}

	// Step 10: finish. Done, one last progress call, then the outcome.
	SetState(EArtifactDownloadManagerState::Done);
	if (bCancelled)
	{
		return;
	}

	const FOnArtifactJobDone Done = MoveTemp(OnDone);
	OnDone = nullptr;
	if (Done)
	{
		Done(Outcome);
	}
}

void FArtifactDownloadManagerJob::FinishOk()
{
	Finish(UE::ArtifactDownloadManager::MakeArtifactError(EArtifactOutcome::Ok, FString()));
}

void FArtifactDownloadManagerJob::HandleServiceError(const FArtifactError& Error)
{
	using namespace UE::ArtifactDownloadManager::JobPrivate;

	if (IsGone(Error))
	{
		// The item or version is gone: its bytes are of no use.
		const bool bHadPart = FArtifactLocalStore::HasPart(Request.TargetPath, FString());
		if (FArtifactLocalStore::DeleteAllParts(Request.TargetPath) && bHadPart)
		{
			UE_LOGF(LogArtifactDownloadManager, Log, "Request %ls: parts for '%ls' deleted, the item or version is gone.", *GetIdText(), *Request.TargetPath);
		}
		Finish(Error);
	}
	else if (Error.Code == EArtifactOutcome::Offline && bBytesMoved)
	{
		// The link fetch failed after bytes moved: one failed attempt.
		HandleFailedAttempt(Error, TEXT("the link fetch failed"));
	}
	else
	{
		Finish(Error);
	}
}

void FArtifactDownloadManagerJob::HandleItemInfo(const FArtifactItemInfoResult& Result)
{
	if (!IsActive())
	{
		return;
	}
	if (Result.HasError())
	{
		HandleServiceError(Result.GetError());
		return;
	}

	AgreementIds.Reset();
	for (const FArtifactAgreement& Agreement : Result.GetValue().Agreements)
	{
		AgreementIds.Add(Agreement.Id);
	}

	if (AgreementIds.IsEmpty())
	{
		// Step 4: fetch a link. No agreements to check first.
		RequestLink();
		return;
	}

	FArtifactService* const Service = Owner.GetService();
	if (Service == nullptr)
	{
		Finish(UE::ArtifactDownloadManager::MakeArtifactError(EArtifactOutcome::InternalError, TEXT("No service URL")));
		return;
	}

	// The one sweep that may accept: at most one accept per agreement per Get.
	const TWeakPtr<FArtifactDownloadManagerJob> WeakSelf = AsShared();
	Sweep = FArtifactAgreementSweep::Start(
	    *Service,
	    RequestId,
	    AgreementIds,
	    Request.AcceptedAgreements,
	    [WeakSelf](FArtifactAgreementSweepResult&& SweepResult)
	    {
		    const TSharedPtr<FArtifactDownloadManagerJob> This = WeakSelf.Pin();
		    if (This.IsValid())
		    {
			    This->HandleFirstSweep(MoveTemp(SweepResult));
		    }
	    }
	);
}

void FArtifactDownloadManagerJob::HandleFirstSweep(FArtifactAgreementSweepResult&& Result)
{
	if (!IsActive())
	{
		return;
	}
	Sweep.Reset();

	if (Result.HasError())
	{
		// An agreement call failed. The part is kept, on a 404 or 410 too.
		Finish(Result.GetError());
		return;
	}
	if (!Result.GetValue().IsEmpty())
	{
		// Before any link is fetched. The part is kept.
		FArtifactError Error = UE::ArtifactDownloadManager::MakeArtifactError(
		    EArtifactOutcome::LicenseRequired, FString::Printf(TEXT("%d agreement(s) not accepted"), Result.GetValue().Num())
		);
		Error.Agreements = MoveTemp(Result.GetValue());
		Finish(Error);
		return;
	}

	// Step 4: fetch a link.
	RequestLink();
}

void FArtifactDownloadManagerJob::HandleSecondSweep(FArtifactAgreementSweepResult&& Result, const FArtifactError& Refusal)
{
	if (!IsActive())
	{
		return;
	}
	Sweep.Reset();

	if (Result.HasError())
	{
		// An agreement call failed. The part is kept, on a 404 or 410 too.
		Finish(Result.GetError());
		return;
	}

	// The list may be empty when the check and the link fetch raced. Still LicenseRequired.
	FArtifactError Error = Refusal;
	Error.Agreements = MoveTemp(Result.GetValue());
	Finish(Error);
}

void FArtifactDownloadManagerJob::FetchFreshLink()
{
	if (!Owner.IsSignedIn())
	{
		Finish(UE::ArtifactDownloadManager::MakeArtifactError(EArtifactOutcome::NotSignedIn, TEXT("Not signed in")));
		return;
	}

	++Attempt;
	if (SetState(EArtifactDownloadManagerState::FetchingLink))
	{
		RequestLink();
	}
}

void FArtifactDownloadManagerJob::RequestLink()
{
	FArtifactService* const Service = Owner.GetService();
	if (Service == nullptr)
	{
		Finish(UE::ArtifactDownloadManager::MakeArtifactError(EArtifactOutcome::InternalError, TEXT("No service URL")));
		return;
	}

	// Once the service has picked, every later link is for that exact version.
	const FString& Version = bHaveLink ? Link.Version : Request.Version;
	const bool bPartOnDisk = bHaveLink || FArtifactLocalStore::HasPart(Request.TargetPath, FString());
	Service->GetDownloadInfo(
	    Request.ItemId, Version, Request.PluginName, bPartOnDisk, FOnArtifactLink::CreateSP(this, &FArtifactDownloadManagerJob::HandleLink)
	);
}

void FArtifactDownloadManagerJob::HandleLink(const FArtifactLinkResult& Result)
{
	if (!IsActive())
	{
		return;
	}

	if (Result.HasError())
	{
		const FArtifactError& Error = Result.GetError();
		FArtifactService* const Service = Owner.GetService();
		if (Error.Code != EArtifactOutcome::LicenseRequired || Service == nullptr)
		{
			HandleServiceError(Error);
			return;
		}
		if (AgreementIds.IsEmpty())
		{
			// Item info named no agreement: nothing to ask about. The list is empty.
			FArtifactError Refusal = Error;
			Refusal.Agreements.Reset();
			Finish(Refusal);
			return;
		}

		// The service refused for an agreement. Ask again which ones, with nothing accepted for the caller.
		const TWeakPtr<FArtifactDownloadManagerJob> WeakSelf = AsShared();
		Sweep = FArtifactAgreementSweep::Start(
		    *Service,
		    RequestId,
		    AgreementIds,
		    TArray<FArtifactAgreement>(),
		    [WeakSelf, Refusal = Error](FArtifactAgreementSweepResult&& SweepResult)
		    {
			    const TSharedPtr<FArtifactDownloadManagerJob> This = WeakSelf.Pin();
			    if (This.IsValid())
			    {
				    This->HandleSecondSweep(MoveTemp(SweepResult), Refusal);
			    }
		    }
		);
		return;
	}

	const FArtifactLink& NewLink = Result.GetValue();
	if (bHaveLink)
	{
		// A retry: only the link is new. Version, size and hash stay as held.
		Link.Url = NewLink.Url;
	}
	else
	{
		Link = NewLink;
		bHaveLink = true;

		// Parts of another file go now.
		FArtifactResult Cleaned = FArtifactLocalStore::CleanStale(Request.TargetPath, Link.Sha256);
		if (Cleaned.HasError())
		{
			Finish(Cleaned.GetError());
			return;
		}

		// A range whose pick is already on disk. Read again: the disk may have changed during the calls.
		Record = FArtifactLocalStore::ReadTrustedRecord(Request.ItemId, Request.TargetPath);
		if (Record.IsSet() && Record->Version.Equals(Link.Version, ESearchCase::CaseSensitive))
		{
			BytesDone = Link.Size;
			FinishOk();
			return;
		}
	}

	OpenPart();
}

void FArtifactDownloadManagerJob::OpenPart()
{
	// Step 5: open the part.
	TValueOrError<int64, FArtifactError> Prepared = FArtifactLocalStore::PreparePart(Request.TargetPath, Link.Sha256, Link.Size);
	if (Prepared.HasError())
	{
		Finish(Prepared.GetError());
		return;
	}

	const int64 ResumeFrom = Prepared.GetValue();
	BytesDone = ResumeFrom;
	if (!bBudgetStarted)
	{
		bBudgetStarted = true;
		FurthestByte = ResumeFrom;
		LastFurthestTime = FPlatformTime::Seconds();
	}

	if (ResumeFrom >= Link.Size)
	{
		// The part is whole: nothing to stream.
		StartVerify();
	}
	else
	{
		StartAttempt(ResumeFrom);
	}
}

void FArtifactDownloadManagerJob::StartAttempt(const int64 ResumeFrom)
{
	// Step 6: stream.
	if (!SetState(EArtifactDownloadManagerState::Downloading))
	{
		return;
	}

	UE_LOGF(LogArtifactDownloadManager, Log, "Request %ls: attempt %d starts at byte %lld of %lld.", *GetIdText(), Attempt, ResumeFrom, Link.Size);

	FArtifactDownloadManagerSpec Spec;
	Spec.Url = Link.Url;
	Spec.PartPath = FArtifactLocalStore::PartPath(Request.TargetPath, Link.Sha256);
	Spec.ExpectedSize = Link.Size;
	Spec.ResumeFrom = ResumeFrom;
	AttemptStartBytes = ResumeFrom;

	FArtifactResult Started = Engine.Start(
	    Spec,
	    FOnArtifactEngineProgress::CreateSP(this, &FArtifactDownloadManagerJob::HandleEngineProgress),
	    FOnArtifactEngineResult::CreateSP(this, &FArtifactDownloadManagerJob::HandleEngineResult)
	);
	if (Started.HasError())
	{
		UE_LOGF(
		    LogArtifactDownloadManager,
		    Warning,
		    "Request %ls: attempt %d could not start: %ls, %ls.",
		    *GetIdText(),
		    Attempt,
		    *UEnum::GetValueAsString(Started.GetError().Code),
		    *Started.GetError().Detail
		);
		HandleAttemptError(Started.GetError());
	}
}

void FArtifactDownloadManagerJob::HandleEngineProgress(const int64 Bytes)
{
	using namespace UE::ArtifactDownloadManager::JobPrivate;

	if (!IsActive())
	{
		return;
	}

	BytesDone = Bytes;
	if (Bytes != AttemptStartBytes)
	{
		bBytesMoved = true;
		bLinkRefused = false;
	}

	// At most 4 calls a second.
	if (FPlatformTime::Seconds() - LastProgressCallTime >= ProgressIntervalSeconds)
	{
		FireProgress();
	}
}

void FArtifactDownloadManagerJob::HandleEngineResult(const FArtifactResult& Result)
{
	if (!IsActive())
	{
		return;
	}

	// The engine has closed the part.
	BytesDone = GetPartSizeOnDisk();
	if (BytesDone != AttemptStartBytes)
	{
		bBytesMoved = true;
		bLinkRefused = false;
	}

	if (!Result.HasError())
	{
		UE_LOGF(
		    LogArtifactDownloadManager, Log, "Request %ls: attempt %d complete, %lld bytes this attempt.", *GetIdText(), Attempt, BytesDone - AttemptStartBytes
		);
		StartVerify();
		return;
	}

	UE_LOGF(
	    LogArtifactDownloadManager,
	    Warning,
	    "Request %ls: attempt %d failed: %ls, %ls, %lld bytes this attempt.",
	    *GetIdText(),
	    Attempt,
	    *UEnum::GetValueAsString(Result.GetError().Code),
	    *Result.GetError().Detail,
	    BytesDone - AttemptStartBytes
	);
	HandleAttemptError(Result.GetError());
}

void FArtifactDownloadManagerJob::HandleAttemptError(const FArtifactError& Error)
{
	if (Error.Code == EArtifactOutcome::NetworkFailed)
	{
		HandleFailedAttempt(Error, TEXT("the download dropped"));
		return;
	}

	if (Error.Code != EArtifactOutcome::ServiceError || Error.HttpStatus == 0)
	{
		// Disk errors, extra bytes and our own bugs. The part is kept.
		Finish(Error);
		return;
	}

	if (Error.HttpStatus == 416)
	{
		// The part is bad. One restart from 0.
		if (bRestartedFor416)
		{
			Finish(Error);
			return;
		}
		bRestartedFor416 = true;
		FArtifactLocalStore::DeletePart(Request.TargetPath, Link.Sha256);
		ResetRetryBudget();
		FetchFreshLink();
		return;
	}

	// Storage refused the link: it may have expired. A fresh one at once, no wait.
	if (bLinkRefused)
	{
		// Two in a row with no bytes in between. Detail is the storage status only.
		Finish(Error);
		return;
	}
	bLinkRefused = true;
	FetchFreshLink();
}

void FArtifactDownloadManagerJob::HandleFailedAttempt(const FArtifactError& Error, const TCHAR* Reason)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::JobPrivate;

	// Step 7: wait, then retry. Only a new furthest byte resets the count and the clock.
	const double Now = FPlatformTime::Seconds();
	const int64 PartSize = GetPartSizeOnDisk();
	if (PartSize > FurthestByte)
	{
		FurthestByte = PartSize;
		AttemptsWithoutProgress = 0;
		LastFurthestTime = Now;
	}
	else
	{
		++AttemptsWithoutProgress;
	}

	const FArtifactLimits& Limits = GetLimits();
	if (AttemptsWithoutProgress >= Limits.AttemptsWithoutProgress || Now - LastFurthestTime >= Limits.SecondsWithoutProgress)
	{
		// Out of budget. The part is kept for the next Get.
		FArtifactError GiveUp = Error;
		GiveUp.Code = EArtifactOutcome::NetworkFailed;
		Finish(GiveUp);
		return;
	}

	// 2, 4, 8, 16, then 30 s, each cut by the jitter.
	const int32 Doublings = FMath::Max(AttemptsWithoutProgress - 1, 0);
	const float FullWait = FMath::Min(Limits.BackoffFirstSeconds * FMath::Pow(2.f, static_cast<float>(Doublings)), Limits.BackoffMaxSeconds);
	RetryInSeconds = FullWait * FMath::FRandRange(1.f - BackoffJitter, 1.f);

	UE_LOGF(
	    LogArtifactDownloadManager, Log, "Request %ls: %ls, retry in %.1f s, %d attempt(s) with no progress.", *GetIdText(), Reason, RetryInSeconds, AttemptsWithoutProgress
	);

	if (!SetState(EArtifactDownloadManagerState::WaitingToRetry))
	{
		return;
	}

	const TWeakPtr<FArtifactDownloadManagerJob> WeakSelf = AsShared();
	RetryTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
	    TEXT("FArtifactDownloadManagerJob"),
	    RetryInSeconds,
	    [WeakSelf](float)
	    {
		    const TSharedPtr<FArtifactDownloadManagerJob> This = WeakSelf.Pin();
		    if (This.IsValid())
		    {
			    This->HandleRetryWaitOver();
		    }
		    return false;
	    }
	);
}

void FArtifactDownloadManagerJob::HandleRetryWaitOver()
{
	RetryTickerHandle.Reset();
	if (!IsActive())
	{
		return;
	}
	RetryInSeconds = 0.f;
	FetchFreshLink();
}

void FArtifactDownloadManagerJob::ResetRetryBudget()
{
	bBudgetStarted = true;
	FurthestByte = 0;
	AttemptsWithoutProgress = 0;
	LastFurthestTime = FPlatformTime::Seconds();
	BytesDone = 0;
}

void FArtifactDownloadManagerJob::StartVerify()
{
	// Step 8: verify. The target is never replaced before the hash matches.
	if (!SetState(EArtifactDownloadManagerState::Verifying))
	{
		return;
	}
	VerifyStartTime = FPlatformTime::Seconds();
	VerifyHandle = FArtifactDownloadManagerEngine::VerifyAsync(
	    FArtifactLocalStore::PartPath(Request.TargetPath, Link.Sha256),
	    Link.Size,
	    Link.Sha256,
	    FOnArtifactEngineResult::CreateSP(this, &FArtifactDownloadManagerJob::HandleVerify)
	);
}

void FArtifactDownloadManagerJob::HandleVerify(const FArtifactResult& Result)
{
	if (!IsActive())
	{
		return;
	}

	const double Seconds = FPlatformTime::Seconds() - VerifyStartTime;
	if (!Result.HasError())
	{
		UE_LOGF(LogArtifactDownloadManager, Log, "Request %ls: verify passed, size and hash match, %.1f s.", *GetIdText(), Seconds);
		DoReplace();
		return;
	}

	const FArtifactError& Failure = Result.GetError();
	if (Failure.Code != EArtifactOutcome::Corrupt)
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "Request %ls: verify could not run: %ls, %.1f s.", *GetIdText(), *Failure.Detail, Seconds);
		Finish(Failure);
		return;
	}

	UE_LOGF(
	    LogArtifactDownloadManager,
	    Error,
	    "Request %ls: verify failed: %ls, %.1f s. The part is deleted%ls.",
	    *GetIdText(),
	    *Failure.Detail,
	    Seconds,
	    bRedownloadedForHash ? TEXT("") : TEXT(" and the file is downloaded again from 0")
	);

	// Known-bad bytes are of no use to this Get or the next.
	FArtifactLocalStore::DeletePart(Request.TargetPath, Link.Sha256);
	if (bRedownloadedForHash)
	{
		// Twice: the content or the hash is wrong.
		BytesDone = 0;
		Finish(Failure);
		return;
	}

	// Once could be a bad resume. One full download from 0.
	bRedownloadedForHash = true;
	ResetRetryBudget();
	FetchFreshLink();
}

void FArtifactDownloadManagerJob::DoReplace()
{
	// Step 9: replace. The callbacks may drop the owner's reference.
	const TSharedRef<FArtifactDownloadManagerJob> Pin = AsShared();

	SetState(EArtifactDownloadManagerState::Finishing);
	if (bFinished)
	{
		// Ended with an error inside the progress call: that outcome stands, nothing is swapped.
		return;
	}

	// A cancel inside the progress call does not stop the swap.
	FArtifactRecord NewRecord;
	NewRecord.ItemId = Request.ItemId;
	NewRecord.Version = Link.Version;
	NewRecord.Size = Link.Size;
	NewRecord.Sha256 = Link.Sha256;
	NewRecord.PluginName = Request.PluginName;

	const bool bOldFileThere = FPaths::FileExists(Request.TargetPath);
	FArtifactResult Replaced = FArtifactLocalStore::Replace(Request.TargetPath, NewRecord);
	if (Replaced.HasError())
	{
		UE_LOGF(
		    LogArtifactDownloadManager,
		    Warning,
		    "Request %ls: replace failed: %ls, %ls. Old file %ls, verified part kept.",
		    *GetIdText(),
		    *UEnum::GetValueAsString(Replaced.GetError().Code),
		    *Replaced.GetError().Detail,
		    bOldFileThere ? TEXT("kept") : TEXT("not there")
		);
	}
	else
	{
		UE_LOGF(
		    LogArtifactDownloadManager,
		    Log,
		    "Request %ls: replace done, old file %ls, record %ls.",
		    *GetIdText(),
		    bOldFileThere ? TEXT("replaced") : TEXT("not there"),
		    FPaths::FileExists(FArtifactLocalStore::RecordPath(Request.TargetPath)) ? TEXT("written") : TEXT("not written")
		);
	}

	if (bCancelled)
	{
		// The swap is whole. The callback is dropped.
		return;
	}

	if (Replaced.HasError())
	{
		Finish(Replaced.GetError());
	}
	else
	{
		FinishOk();
	}
}

int64 FArtifactDownloadManagerJob::GetPartSizeOnDisk() const
{
	const FString PartPath = FArtifactLocalStore::PartPath(Request.TargetPath, Link.Sha256);
	return PartPath.IsEmpty() ? 0 : FMath::Max<int64>(IFileManager::Get().FileSize(*PartPath), 0);
}

FString FArtifactDownloadManagerJob::GetIdText() const
{
	return RequestId.ToString(EGuidFormats::DigitsWithHyphensLower);
}

#undef LOCTEXT_NAMESPACE
