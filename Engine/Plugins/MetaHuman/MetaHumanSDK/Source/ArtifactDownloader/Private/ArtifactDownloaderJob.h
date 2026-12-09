// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include "ArtifactAgreementSweep.h"
#include "ArtifactDownloaderCommon.h"
#include "ArtifactDownloaderEngine.h"
#include "ArtifactDownloaderTypes.h"
#include "ArtifactLocalStore.h"
#include "ArtifactService.h"

/** What a job asks of the subsystem. */
class IArtifactJobOwner
{
public:
	virtual ~IArtifactJobOwner() = default;

	/** True when the service client sends no token. A request then needs no sign-in. */
	virtual bool IsAnonymous() const = 0;

	/** True when the host says signed in and a token is at hand. False with no host. */
	virtual bool IsSignedIn() const = 0;

	/** True when the host says signed in, with or without a token. False with no host. */
	virtual bool IsHostSignedIn() const = 0;

	/** The service client, or null when the settings give no URL. Outlives the job. */
	virtual FArtifactService* GetService() = 0;
};

/** The job is over. The owner fires the caller's OnComplete. */
using FOnArtifactJobDone = TFunction<void(const FArtifactOutcome&)>;

/** One Get as a state machine. Game thread only. Fires OnProgress itself; never fires OnComplete. */
class FArtifactDownloaderJob : public TSharedFromThis<FArtifactDownloaderJob>
{
public:
	FArtifactDownloaderJob(const FArtifactGetRequest& Request, const FGuid& RequestId, IArtifactJobOwner& Owner, FOnArtifactJobDone OnDone);

	/** Same as Shutdown. */
	~FArtifactDownloaderJob();

	FArtifactDownloaderJob(const FArtifactDownloaderJob&) = delete;
	FArtifactDownloaderJob& operator=(const FArtifactDownloaderJob&) = delete;

	/** One progress call with Queued. For a job that has to wait. */
	void ReportQueued();

	/** Runs the Get. Call once, from a tick, never inside GetItem. */
	void Start();

	/** No progress and no OnDone after this returns. Part kept. Safe before Start and inside a callback. */
	void Cancel();

	/** Ends the Get now with Error: Done progress, then OnDone. Part kept. No effect once finished. */
	void EndNow(const FArtifactError& Error);

	/** Cancel, then wait until the hash worker has let go of the file. For editor close. */
	void Shutdown();

	/** True once OnDone fired or Cancel ran. */
	bool IsFinished() const;

	const FGuid& GetRequestId() const;

	/** The request as asked. The owner fires its OnComplete. */
	const FArtifactGetRequest& GetRequest() const;

private:
	/** False once finished or cancelled. */
	bool IsActive() const;

	/** Logs the change and makes one progress call. False when the callback ended the job. */
	bool SetState(const EArtifactDownloaderState NewState);

	/** One progress call. */
	void FireProgress();

	/** Stops the engine, the verify, the sweep and the wait. */
	void StopWork();

	/** The one way a Get ends: Done progress, then OnDone. */
	void Finish(const FArtifactError& Error);
	void FinishOk();

	/** Any error from a service call. */
	void HandleServiceError(const FArtifactError& Error);

	void HandleItemInfo(const FArtifactItemInfoResult& Result);

	/** Keeps the agreement ids item info names. */
	void SetAgreementIds(const FArtifactItemInfo& Info);
	void HandleFirstSweep(FArtifactAgreementSweepResult&& Result);

	void HandleSecondSweep(FArtifactAgreementSweepResult&& Result, const FArtifactError& Refusal);

	/** Checks sign-in, then asks for a new link for the held version. */
	void FetchFreshLink();
	void RequestLink();
	void HandleLink(const FArtifactLinkResult& Result);

	void OpenPart();
	void StartAttempt(const int64 ResumeFrom);
	void HandleEngineProgress(const int64 Bytes);
	void HandleEngineResult(const FArtifactResult& Result);
	void HandleAttemptError(const FArtifactError& Error);

	/** A drop, or a link fetch that failed after bytes moved. Waits and retries, or gives up. */
	void HandleFailedAttempt(const FArtifactError& Error, const TCHAR* Reason);
	void HandleRetryWaitOver();

	/** The part is gone: the retry count and clock start again from byte 0. */
	void ResetRetryBudget();

	void StartVerify();
	void HandleVerify(const FArtifactResult& Result);
	void DoReplace();

	/** Bytes in the part on disk, 0 when there is none. */
	int64 GetPartSizeOnDisk() const;

	/** The request id as the log shows it. */
	FString GetIdText() const;

	FArtifactGetRequest Request;
	FGuid RequestId;
	IArtifactJobOwner& Owner;
	FOnArtifactJobDone OnDone;

	FArtifactDownloaderEngine Engine;
	FArtifactVerifyHandle VerifyHandle;
	TSharedPtr<FArtifactAgreementSweep> Sweep;
	FTSTicker::FDelegateHandle RetryTickerHandle;

	EArtifactDownloaderState State = EArtifactDownloaderState::Queued;
	bool bStarted = false;
	bool bCancelled = false;

	/** Set when the finish begins. */
	bool bFinished = false;

	/** The trusted record read at the start. */
	TOptional<FArtifactRecord> Record;

	/** Agreement ids from item info. */
	TArray<FString> AgreementIds;

	/** Anonymous only: the agreements the caller accepted, sent with each link fetch. */
	TArray<FArtifactAgreement> AcceptedForLink;

	/** The service's pick, held for the whole Get. Url is the newest link. Never logged. */
	FArtifactLink Link;
	bool bHaveLink = false;

	int64 BytesDone = 0;
	int32 Attempt = 1;
	float RetryInSeconds = 0.f;

	/** Part size when the running attempt began. */
	int64 AttemptStartBytes = 0;

	/** True once file bytes moved in this Get. */
	bool bBytesMoved = false;

	/** Storage refused the last link and no bytes came since. */
	bool bLinkRefused = false;

	/** One restart from 0 after a 416 is used up. */
	bool bRestartedFor416 = false;

	/** One full re-download after a wrong hash is used up. */
	bool bRedownloadedForHash = false;

	bool bBudgetStarted = false;
	int64 FurthestByte = 0;
	int32 AttemptsWithoutProgress = 0;

	/** FPlatformTime::Seconds of the last new furthest byte. */
	double LastFurthestTime = 0.0;

	/** FPlatformTime::Seconds of the last progress call. */
	double LastProgressCallTime = 0.0;

	double StartTime = 0.0;
	double VerifyStartTime = 0.0;
};

namespace UE::ArtifactDownloader
{
/**
 * One sentence a user can read. For Refused: the service's sentence when it sent one.
 * bHostSignedIn picks the NotSignedIn sentence: the sign-in may have expired, or sign in.
 */
[[nodiscard]] FText MakeOutcomeMessage(const EArtifactOutcome Code, const FString& ServiceMessage, const bool bHostSignedIn);
} // namespace UE::ArtifactDownloader
