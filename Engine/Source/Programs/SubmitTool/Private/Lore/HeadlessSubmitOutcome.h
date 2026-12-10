// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HeadlessValidate.h"
#include "Lore/LoreChangelistService.h"
#include "Models/SCFile.h"

class FJsonObject;
class FJsonValue;
struct FLoreAttributeOutcome;

// What the headless -auto-submit wait observed, for both providers.
struct FHeadlessSubmitObservation
{
	bool bEnteredSubmitting = false;
	bool bSubmitDone = false;
	bool bSubmitSuccess = false;
	bool bSubmitAborted = false;
	bool bPresubmitFailed = false;
	// -dry-run: the submit ran up to the p4 submit, which it skipped.
	bool bDryRun = false;
	// The shelf deleted for the submit could not be restored; a dry run then fails.
	bool bShelfNotRestored = false;
	// Review outcome after a successful submit (Lore change request); not attempted elsewhere.
	bool bReviewAttempted = false;
	bool bReviewSucceeded = false;
	// Lore: a commit or push still running on the worker when the wait ended.
	bool bLoreSubmitInFlight = false;
	// Lore: the push succeeded. The revision is on the remote whatever the submit callback reported.
	bool bLorePushed = false;
	// Lore: only a push makes a submit; with bLoreCommitOnly a successful local commit is COMMITTED.
	bool bLoreMode = false;
	bool bLoreCommitOnly = false;
	// Lore: the submit only created or updated the change request; a successful one is REVIEW_UPDATED.
	bool bLoreReviewOnly = false;
	ELoreSubmitFailure LoreFailure = ELoreSubmitFailure::None;

	// Whether the change reached the server: the Perforce submit succeeded, or the Lore push did.
	bool IsSubmitted() const { return bLorePushed || (!bLoreMode && bSubmitDone && bSubmitSuccess); }
};

struct FHeadlessSubmitOutcome
{
	EValidateExitCode ExitCode = EValidateExitCode::Passed;
	const TCHAR* Verdict = TEXT("SUBMITTED");
};

// Maps the -auto-submit observation to the exit code and verdict HeadlessValidate reports. Kept apart
// from HeadlessValidateLoop so the mapping is testable without a running model.
class FHeadlessSubmitOutcomeMapper
{
public:
	static FHeadlessSubmitOutcome Map(const FHeadlessSubmitObservation& InObservation);
	// result.failure_reason for a Lore submit that did not reach the remote: submit_timeout, presubmit_failed,
	// the Lore step that failed (FLoreChangelistService::GetFailureName), review_failed for a change request
	// only submit, or aborted. Empty when submitted, committed or the change request was updated.
	static const TCHAR* GetSubmitFailureReason(const FHeadlessSubmitObservation& InObservation);

	// How long the change request phase after a push may take: every request it can make, each with
	// its own timeout (120 s when none is set), plus a margin for the ticks between requests.
	static double GetReviewPhaseDeadlineSeconds(double InRequestTimeoutSeconds, int32 InMaxRequests);

	// result.files[]: {path, action} for the first InMaxFiles files. True when InFiles held more.
	static bool BuildResultFiles(const TArray<FSCFileRef>& InFiles, int32 InMaxFiles, TArray<TSharedPtr<FJsonValue>>& OutFiles);

	// result.attributes: {succeeded, count, alterations, timed_out?, revision?, change_request?}.
	static TSharedRef<FJsonObject> BuildResultAttributes(const FLoreAttributeOutcome& InOutcome, bool bInTimedOut);
};
