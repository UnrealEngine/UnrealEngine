// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/HeadlessSubmitOutcome.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Lore/LoreAttributes.h"

FHeadlessSubmitOutcome FHeadlessSubmitOutcomeMapper::Map(const FHeadlessSubmitObservation& InObservation)
{
	FHeadlessSubmitOutcome Outcome;
	if (InObservation.bDryRun && !InObservation.bShelfNotRestored)
	{
		Outcome.ExitCode = EValidateExitCode::DryRun;
		Outcome.Verdict = TEXT("DRY_RUN");
	}
	else if (InObservation.IsSubmitted())
	{
		if (InObservation.bReviewAttempted && !InObservation.bReviewSucceeded)
		{
			Outcome.ExitCode = EValidateExitCode::ReviewFailed;
			Outcome.Verdict = TEXT("SUBMITTED_REVIEW_FAILED");
		}
		else
		{
			Outcome.ExitCode = EValidateExitCode::Passed;
			Outcome.Verdict = TEXT("SUBMITTED");
		}
	}
	else if (InObservation.bLoreMode && InObservation.bLoreCommitOnly && !InObservation.bLoreReviewOnly && InObservation.bSubmitDone && InObservation.bSubmitSuccess)
	{
		Outcome.ExitCode = EValidateExitCode::Passed;
		Outcome.Verdict = TEXT("COMMITTED");
	}
	else if (InObservation.bLoreMode && InObservation.bLoreReviewOnly && InObservation.bSubmitDone && InObservation.bSubmitSuccess)
	{
		Outcome.ExitCode = EValidateExitCode::Passed;
		Outcome.Verdict = TEXT("REVIEW_UPDATED");
	}
	else if (!InObservation.bEnteredSubmitting)
	{
		// Declined before Submitting began (a submit-time gate): nothing was submitted.
		Outcome.ExitCode = EValidateExitCode::NotSubmitted;
		Outcome.Verdict = TEXT("NOT_SUBMITTED");
	}
	else
	{
		Outcome.ExitCode = EValidateExitCode::SubmitFailed;
		// Only an unfinished wait is a timeout; a presubmit failure or a fallback to idle is a failure.
		const bool bFinished = InObservation.bSubmitDone || InObservation.bSubmitAborted || InObservation.bPresubmitFailed;
		Outcome.Verdict = bFinished && !InObservation.bLoreSubmitInFlight ? TEXT("SUBMIT_FAILED") : TEXT("SUBMIT_TIMEOUT");
	}
	return Outcome;
}

const TCHAR* FHeadlessSubmitOutcomeMapper::GetSubmitFailureReason(const FHeadlessSubmitObservation& InObservation)
{
	const FHeadlessSubmitOutcome Outcome = Map(InObservation);
	if (Outcome.ExitCode != EValidateExitCode::SubmitFailed)
	{
		return TEXT("");
	}
	if (InObservation.bLoreSubmitInFlight || !(InObservation.bSubmitDone || InObservation.bSubmitAborted || InObservation.bPresubmitFailed))
	{
		return TEXT("submit_timeout");
	}
	if (InObservation.bPresubmitFailed)
	{
		return TEXT("presubmit_failed");
	}
	const TCHAR* LoreStep = FLoreChangelistService::GetFailureName(InObservation.LoreFailure);
	if (*LoreStep != TEXT('\0'))
	{
		return LoreStep;
	}
	// A change request only submit fails without a Lore step only when its change request does.
	return InObservation.bLoreReviewOnly && InObservation.bSubmitDone ? TEXT("review_failed") : TEXT("aborted");
}

double FHeadlessSubmitOutcomeMapper::GetReviewPhaseDeadlineSeconds(double InRequestTimeoutSeconds, int32 InMaxRequests)
{
	// A timeout of zero leaves requests to the HTTP default; the phase still ends.
	const double PerRequest = InRequestTimeoutSeconds > 0.0 ? InRequestTimeoutSeconds : 120.0;
	return PerRequest * FMath::Max(1, InMaxRequests) + 10.0;
}

bool FHeadlessSubmitOutcomeMapper::BuildResultFiles(const TArray<FSCFileRef>& InFiles, int32 InMaxFiles, TArray<TSharedPtr<FJsonValue>>& OutFiles)
{
	OutFiles.Reset();
	for (const FSCFileRef& File : InFiles)
	{
		if (OutFiles.Num() >= InMaxFiles)
		{
			return true;
		}
		TSharedRef<FJsonObject> FileObject = MakeShared<FJsonObject>();
		FileObject->SetStringField(TEXT("path"), File->GetFilename());
		FileObject->SetStringField(TEXT("action"), File->IsAdded() ? TEXT("add") : File->IsDeleted() ? TEXT("delete") : TEXT("edit"));
		OutFiles.Add(MakeShared<FJsonValueObject>(FileObject));
	}
	return false;
}

TSharedRef<FJsonObject> FHeadlessSubmitOutcomeMapper::BuildResultAttributes(const FLoreAttributeOutcome& InOutcome, bool bInTimedOut)
{
	const auto MakeSubject = [](const FLoreAttributeWrite& InWrite)
	{
		TSharedRef<FJsonObject> Subject = MakeShared<FJsonObject>();
		Subject->SetStringField(TEXT("id"), InWrite.Id);
		Subject->SetBoolField(TEXT("written"), InWrite.bWritten);
		if (!InWrite.bWritten)
		{
			Subject->SetStringField(TEXT("error"), InWrite.Error);
		}
		return Subject;
	};

	TSharedRef<FJsonObject> Attributes = MakeShared<FJsonObject>();
	Attributes->SetBoolField(TEXT("succeeded"), InOutcome.IsSuccess());
	Attributes->SetNumberField(TEXT("count"), InOutcome.NumAttributes);
	Attributes->SetNumberField(TEXT("alterations"), InOutcome.Alterations);
	if (bInTimedOut)
	{
		Attributes->SetBoolField(TEXT("timed_out"), true);
	}
	if (InOutcome.Revision.IsRequested())
	{
		Attributes->SetObjectField(TEXT("revision"), MakeSubject(InOutcome.Revision));
	}
	if (InOutcome.ChangeRequest.IsRequested())
	{
		Attributes->SetObjectField(TEXT("change_request"), MakeSubject(InOutcome.ChangeRequest));
	}
	return Attributes;
}
