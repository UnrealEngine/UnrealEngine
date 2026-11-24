// Copyright Epic Games, Inc. All Rights Reserved.

#include "HeadlessValidate.h"

#include "Async/TaskGraphInterfaces.h"
#include "CommandLine/CmdLineParameters.h"
#include "Configuration/Configuration.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HeadlessEventStream.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Internationalization/Regex.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/IReviewService.h"
#include "Logic/Services/Interfaces/ITelemetryService.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Logic/Validators/ValidatorDefinition.h"
#include "Lore/CrowdReviewService.h"
#include "Lore/HeadlessSubmitOutcome.h"
#include "Lore/LoreAttributes.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/LoreReviewChoice.h"
#include "Lore/LoreOfficialBranch.h"
#include "Lore/LoreRuntime.h"
#include "Misc/CoreDelegates.h"
#include "Models/ModelInterface.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Stats/StatsSystem.h"

static TSharedRef<FJsonObject> ParseValidatorMessage(const FString& InMessage)
{
	TSharedRef<FJsonObject> Msg = MakeShared<FJsonObject>();

	// Some validators prefix each message with a "[Validator Name] " tag, e.g.
	// "[Review] <file>(<line>): error: logic: ...". Strip it before parsing so the tag neither
	// folds into the file capture nor leaks into `text` on the unstructured fallback below.
	// Keep the original when nothing follows the tag, rather than emitting an empty `text`.
	FString Message = InMessage;
	int32 CloseBracket = INDEX_NONE;
	if (Message.StartsWith(TEXT("[")) && Message.FindChar(TEXT(']'), CloseBracket))
	{
		FString Remainder = Message.RightChop(CloseBracket + 1);
		Remainder.TrimStartInline();
		if (!Remainder.IsEmpty())
		{
			Message = MoveTemp(Remainder);
		}
	}

	// <file>(<line>): <severity>: [<category>: ]<text> - category is optional (compiler-style lines
	// omit it), severity/category may contain digits or hyphens, and the file capture is non-greedy
	// so a "(123):" inside the message text isn't folded into it.
	const FRegexPattern Pattern(TEXT("^(.+?)\\((\\d+)\\): ([A-Za-z][\\w-]*): (?:([A-Za-z][\\w-]*): )?(.*)$"));
	FRegexMatcher Matcher(Pattern, Message);
	if (Matcher.FindNext())
	{
		Msg->SetStringField(TEXT("file"), Matcher.GetCaptureGroup(1));
		Msg->SetNumberField(TEXT("line"), FCString::Atoi(*Matcher.GetCaptureGroup(2)));
		Msg->SetStringField(TEXT("severity"), Matcher.GetCaptureGroup(3));
		const FString Category = Matcher.GetCaptureGroup(4);
		if (!Category.IsEmpty())
		{
			Msg->SetStringField(TEXT("category"), Category);
		}
		Msg->SetStringField(TEXT("text"), Matcher.GetCaptureGroup(5));
	}
	else
	{
		Msg->SetStringField(TEXT("text"), Message);
	}
	return Msg;
}

static const TCHAR* LexValidationState(EValidationStates InState)
{
	switch (InState)
	{
	case EValidationStates::Not_Run:        return TEXT("not_run");
	case EValidationStates::Skipped:        return TEXT("skipped");
	case EValidationStates::Not_Applicable: return TEXT("not_applicable");
	case EValidationStates::Running:        return TEXT("running");
	case EValidationStates::Valid:          return TEXT("valid");
	case EValidationStates::Failed:         return TEXT("failed");
	case EValidationStates::Timeout:        return TEXT("timeout");
	case EValidationStates::Queued:         return TEXT("queued");
	case EValidationStates::Disabled:       return TEXT("disabled");
	}
	return TEXT("unknown");
}

static const TCHAR* LexAppState(ESubmitToolAppState InState)
{
	switch (InState)
	{
	case ESubmitToolAppState::None:                return TEXT("none");
	case ESubmitToolAppState::Initializing:        return TEXT("initializing");
	case ESubmitToolAppState::WaitingUserInput:    return TEXT("ready");
	case ESubmitToolAppState::Errored:             return TEXT("errored");
	case ESubmitToolAppState::P4BlockingOperation: return TEXT("p4_blocking_operation");
	case ESubmitToolAppState::Submitting:          return TEXT("submitting");
	case ESubmitToolAppState::Finished:            return TEXT("finished");
	}
	return TEXT("unknown");
}

static TSharedRef<FJsonObject> MakeValidatorEvent(const FValidatorBase& InValidator)
{
	TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("validator_finished"));
	Event->SetStringField(TEXT("id"), InValidator.GetValidatorNameId().ToString());
	Event->SetStringField(TEXT("name"), InValidator.GetValidatorName());
	Event->SetStringField(TEXT("state"), LexValidationState(InValidator.GetState()));
	Event->SetBoolField(TEXT("required"), InValidator.Definition->IsRequired);
	Event->SetNumberField(TEXT("duration_s"), InValidator.GetRunTime());
	const auto AddMessages = [&Event](const TCHAR* Field, const TArray<FString>& Messages)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		TSet<FString> Seen;
		for (const FString& Message : Messages)
		{
			bool bAlreadySeen = false;
			Seen.Add(Message, &bAlreadySeen);
			if (!bAlreadySeen) // validators repeat messages across internal retries
			{
				Values.Add(MakeShared<FJsonValueObject>(ParseValidatorMessage(Message)));
			}
		}
		Event->SetArrayField(Field, Values);
	};
	AddMessages(TEXT("errors"), InValidator.GetErrorMessages());
	AddMessages(TEXT("warnings"), InValidator.GetWarningMessages());
	return Event;
}

// -validate's event schema for -events-file=<path>; FHeadlessEventStream documents the stream
// mechanics. The stream opens with "session_start" and ends with "result".
//
// Schema (schema_version 1). Envelope on every event: {event, seq, utc(ISO-8601 Z)}.
//   session_start      + {schema_version, tool, mode, provider, provider_reason, cl, state, create_review?, create_review_source?,
//                         official_branch?, official_stream?, official_depot_root?,
//                         official_depot_root_source?, official_branch_source?, official_chain?}
//   session_state      + {from, to}                    app-state transition
//   validation_start   + {}
//   validator_finished + {id, name, state, required, duration_s, errors[], warnings[]}
//   submit_start       + {}                            only with -auto-submit
//   result             + {schema_version, cl, provider, stream, verdict, exit_code, submittable,
//                         summary, required_failed, optional_failed, skipped,
//                         submitted_cl?, committed_revision?, pushed_revision?, earlier_revisions_pushed?,
//                         remote_head_before_push?, failure_reason?, submit_warnings[]?, validators[], files[],
//                         files_truncated?, files_total?, review?, attributes?,
//                         official_branch?, official_stream?, official_depot_root?,
//                         official_depot_root_source?, official_branch_source?, official_chain?}
//
// `state` on validator_finished and result.validators[] is the validator status; session_start's
// `state` and session_state's `from`/`to` are app states, drawn from a different set of values.
// `required` mirrors the validator's IsRequired flag, which is narrower than what gates submission:
// an optional validator marked bRequireCompleteWhenOptional also blocks it. Read `submittable`
// (result) for that. `verdict`
// is one of GREEN | GREEN_WITH_WARNINGS | VALIDATION_FAILED | SESSION_ERRORED | TIMEOUT |
// SUBMITTED | SUBMITTED_REVIEW_FAILED | SUBMIT_FAILED | SUBMIT_TIMEOUT | NOT_SUBMITTED | COMMITTED. `exit_code`
// is 0-6, or 8 (SUBMITTED_REVIEW_FAILED: Lore only, with change request creation on: committed and
// pushed but the change request was not created; `review` carries the error and create_url); more
// than one verdict can map to the same code, so read `verdict` when the distinction matters.
// COMMITTED (Lore, -commit-only, exit 0): committed locally as `committed_revision`, not pushed. On Lore
// SUBMITTED needs a push: then `submitted_cl` == `pushed_revision`.
// The official_* fields are emitted on Lore only: the official (non-user) branch the current branch
// descends from, its Perforce stream (the p4-stream branch metadata, or the depot root derived from
// config) and the rule that picked it: metadata | pattern | first_parent | none, or pending on
// session_start when the bounded wait ended first. `official_chain` is how the branches were read:
// parents | stack (a parent was unreadable, the branch's stack was used) | partial (only the branches
// read before the unreadable one). With [SubmitTool.Lore] bRequireOfficialDepotRoot and no depot root,
// the session errors (SESSION_ERRORED) right after session_start. `official_depot_root`
// is the root depot paths are built under (trailing "/"; empty when none is known), and
// `official_depot_root_source` its origin: p4-depot-path | p4-stream (metadata) | config. `stream` stays the
// current Lore branch. session_start waits a bounded time for the first resolution.
// `provider_reason` is the rule that chose the provider: explicit (-provider) | p4-args (-cl, -server,
// -client or -user given; Perforce also on a root holding a Lore marker) | p4-config (a P4CONFIG file in
// the root) | lore-marker | disabled (SUBMITTOOL_DISABLE_LORE=1) | default. `cl` is
// the -cl value on Perforce and the -revision value on Lore.
// On Lore, `submitted_cl` is the pushed revision hash, and `committed_revision?` names a revision
// that was committed locally but not pushed (SUBMIT_FAILED, COMMITTED); that commit is kept, never
// undone, and `-revision <it> -auto-submit` validates and pushes it. With -revision a submit pushes
// that revision when it is the branch's unpushed local head, and never commits.
// A Lore push publishes every local revision of the branch the remote lacks: `remote_head_before_push`
// is the remote head when the submit started (empty for a branch the push created) and
// `earlier_revisions_pushed` is true when the push may have published revisions besides `submitted_cl`'s.
// `failure_reason?` (Lore, NOT_SUBMITTED | SUBMIT_FAILED | SUBMIT_TIMEOUT): not_accepted |
// integration_required | not_ready | submit_refused | declined | presubmit_failed |
// precommit_check_failed | commit_failed | push_failed | aborted | submit_timeout.
// `submit_warnings[]?` (Lore) are texts the submit reported without stopping, e.g. committed files
// that differ from the validated ones.
// `create_review?` (Lore only) says whether a submit creates or updates the change request after a
// successful push, and `create_review_source?` where that came from: command_line (-create-review /
// -no-create-review / -commit-only) or config ([SubmitTool.Lore] bCreateReviewOnSubmit); a headless
// run does not read the GUI choices.
// With it false nothing is sent to the change request service, `review` is absent and a pushed submit is SUBMITTED.
// `submit_in_flight?` (Lore, SUBMIT_TIMEOUT) is true when a commit or push was still running when the
// wait ended; its outcome is then not reported.
// `pushed_revision?` (Lore) is the revision the last submit pushed, emitted whenever a push succeeded,
// whatever the verdict. Under -auto-submit a Lore submit completes at the push; creating the change
// request is a separate phase with its own deadline (the request timeout times the requests one creation
// can make), and `review.timed_out` is true when that phase was stopped at its deadline.
// `attributes?` (Lore, [SubmitTool.Lore] bWriteTagAttributes): the commit message's tags recorded as Lore Web
// API attributes after the commit (pushed or not) and after the change request, as a last phase with its own
// deadline: {succeeded, count, alterations, timed_out?, revision?: {id, written, error?}, change_request?: {id,
// written, error?}}. Absent when nothing was sent. A failure never changes `verdict` or `exit_code`.
// result.files[] lists {path, action} for at most 1000 files; for a larger change `files_truncated` is
// true and `files_total` the full count.
// Fields added within schema_version 1 are additive: a consumer ignores fields it does not know, and
// existing fields keep their names and values (`provider` stays "Perforce" or "Lore").
// result.validators[] lists {id, name, state, required}; not-applicable and disabled validators are
// omitted from it and counted in `skipped` instead. The actionable findings live
// on each validator's validator_finished event. Each finding in errors[]/warnings[] is
// {file, line, severity, category?, text} - decomposed from the validator's canonical
// "<path>(<line>): <severity>: [<category>: ]<text>" message so consumers never regex the log;
// a message that doesn't match falls back to {text}. `category` is heuristic: a message whose text
// begins with a "word: " token can report that token as the category. `summary` (result) is a
// one-line recap.

// Drives the model with no Slate application. Validators, their incremental caching, and their
// LogValidators output are identical to a GUI session - only the driver differs - so existing
// log tooling works unchanged on a headless run's -abslog. Returns an EValidateExitCode.
namespace HeadlessValidatePrivate
{
	void SetOfficialBranchFields(const TSharedRef<FJsonObject>& InEvent, const FLoreOfficialBranch& InOfficial)
	{
		InEvent->SetStringField(TEXT("official_branch"), InOfficial.Branch);
		InEvent->SetStringField(TEXT("official_stream"), InOfficial.Stream);
		InEvent->SetStringField(TEXT("official_depot_root"), InOfficial.DepotRoot);
		InEvent->SetStringField(TEXT("official_depot_root_source"), InOfficial.DepotRootSource);
		InEvent->SetStringField(TEXT("official_branch_source"), InOfficial.bPending ? TEXT("pending") : LexToString(InOfficial.Source));
		InEvent->SetStringField(TEXT("official_chain"), LexToString(InOfficial.ChainSource));
	}
}

int32 HeadlessValidateLoop(FModelInterface* ModelInterface)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(HeadlessValidateLoop);

	FString EventsFilePath;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::EventsFile, EventsFilePath);
	FHeadlessEventStream EventStream(EventsFilePath);

	FString CLId;
	FCmdLineParameters::Get().GetValue(ModelInterface->IsLoreMode() ? FSubmitToolCmdLine::LoreRevision : FSubmitToolCmdLine::P4ChangeList, CLId);
	const FSubmitToolProviderSelection ProviderSelection = FCmdLineParameters::Get().GetProviderSelection();

	const TSharedPtr<ISTSourceControlService> SourceControlService = ModelInterface->GetServiceProvider()->GetService<ISTSourceControlService>();
	// The resolution session_start reported; result falls back to it when the session ended before the changelist state applied it.
	FLoreOfficialBranch SessionOfficial;
	const FString ProviderName = SourceControlService.IsValid() ? SourceControlService->GetProviderName() : FString();

	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("session_start"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("tool"), TEXT("SubmitTool"));
		Event->SetStringField(TEXT("mode"), TEXT("validate"));
		Event->SetStringField(TEXT("provider"), ProviderName);
		Event->SetStringField(TEXT("provider_reason"), FSubmitToolProviderSelector::GetReasonName(ProviderSelection.Reason));
		Event->SetStringField(TEXT("cl"), CLId);
		Event->SetStringField(TEXT("state"), LexAppState(FModelInterface::GetState()));
		if (ModelInterface->IsLoreMode())
		{
			const FLoreReviewChoice& ReviewChoice = ModelInterface->GetLoreReviewChoice();
			Event->SetBoolField(TEXT("create_review"), ReviewChoice.bCreateReview);
			Event->SetStringField(TEXT("create_review_source"), FLoreReviewChoiceResolver::GetSourceName(ReviewChoice.Source));
			constexpr double OfficialBranchWaitSeconds = 60.0;
			SessionOfficial = ModelInterface->WaitForLoreOfficialBranch(OfficialBranchWaitSeconds);
			const FLoreOfficialBranch& Official = SessionOfficial;
			HeadlessValidatePrivate::SetOfficialBranchFields(Event, Official);
			// A resolution still running is left to the submit gate, which refuses until it is known.
			const FString NoDepotRoot = Official.bAttempted ? FLoreChangelistService::EvaluateOfficialDepotRoot(ModelInterface->GetParameters().LoreParameters, Official) : FString();
			if (!NoDepotRoot.IsEmpty())
			{
				UE_LOGF(LogSubmitTool, Error, "Lore: %ls.", *NoDepotRoot);
				FModelInterface::SetErrorState();
			}
		}
		EventStream.Emit(Event);
	}

	// A real submit transitions through Submitting; a submit declined by a gate (incompatible files,
	// an unaccepted confirm) returns from StartSubmitProcess without ever reaching it. Tracking this
	// lets the submit-wait below tell "declined, never started" (NOT_SUBMITTED) from "started then
	// fell back" (SUBMIT_FAILED).
	bool bEnteredSubmitting = false;
	const FDelegateHandle StateChangedHandle = FModelInterface::OnStateChanged.AddLambda(
		[&EventStream, &bEnteredSubmitting](const ESubmitToolAppState InFrom, const ESubmitToolAppState InTo)
		{
			if (InTo == ESubmitToolAppState::Submitting)
			{
				bEnteredSubmitting = true;
			}
			TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("session_state"));
			Event->SetStringField(TEXT("from"), LexAppState(InFrom));
			Event->SetStringField(TEXT("to"), LexAppState(InTo));
			EventStream.Emit(Event);
		});

	const FDelegateHandle SingleFinishedHandle = ModelInterface->AddSingleValidatorFinishedCallback(
		FOnSingleTaskFinished::FDelegate::CreateLambda([&EventStream](const FValidatorBase& InValidator)
		{
			EventStream.Emit(MakeValidatorEvent(InValidator));
		}));

	double DeltaTime = 0.0;
	double LastTime = FPlatformTime::Seconds();
	const double StartTime = LastTime;
	constexpr float FrameTime = 1.0f / 30;
	constexpr double TimeoutSeconds = 7200.0;
	constexpr double SettleTimeoutSeconds = 120.0;
	constexpr double SubmitTimeoutSeconds = 600.0;
	// Files listed in result.files[]; a larger change sets files_truncated.
	constexpr int32 MaxResultFiles = 1000;

	// The Lore changelist service; null for Perforce.
	const TSharedPtr<FLoreChangelistService> LoreChangelist = ModelInterface->IsLoreMode()
		? StaticCastSharedPtr<FLoreChangelistService>(ModelInterface->GetServiceProvider()->GetService<IChangelistService>())
		: nullptr;
	bool bReviewPhaseTimedOut = false;
	bool bAttributePhaseTimedOut = false;

	// Shared by the tick loops below so they cannot drift apart.
	const auto EndFrame = [&DeltaTime, &LastTime, FrameTime]()
	{
		FPlatformProcess::Sleep(FMath::Max<float>(0.f, FrameTime - static_cast<float>(FPlatformTime::Seconds() - LastTime)));
		DeltaTime = FPlatformTime::Seconds() - LastTime;
		LastTime = FPlatformTime::Seconds();
		UE::Stats::FStats::AdvanceFrame(false);
		FCoreDelegates::OnEndFrame.Broadcast();
	};

	bool bValidationStarted = false;
	bool bQueueFinished = false;
	const FDelegateHandle QueueFinishedHandle = ModelInterface->AddValidationFinishedCallback(
		FOnTaskFinished::FDelegate::CreateLambda([&bQueueFinished](bool) { bQueueFinished = true; }));

	EValidateExitCode ExitCode = EValidateExitCode::Passed;
	const TCHAR* Verdict = TEXT("GREEN");
	// The caller asked for machine-readable output; a verdict it cannot read would look like success.
	const bool bRunValidation = !EventStream.HasOpenFailed();
	if (!bRunValidation)
	{
		UE_LOGF(LogSubmitTool, Error, "Headless -validate: no events file, aborting before validation.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("SESSION_ERRORED");
	}
	while (bRunValidation)
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FTSTicker::GetCoreTicker().Tick(DeltaTime);

		const ESubmitToolAppState State = FModelInterface::GetState();
		if (State == ESubmitToolAppState::Errored)
		{
			UE_LOGF(LogSubmitTool, Error, "Headless -validate: session errored before validation completed; see the errors above.");
			ExitCode = EValidateExitCode::SessionError;
			Verdict = TEXT("SESSION_ERRORED");
			break;
		}
		if (IsEngineExitRequested())
		{
			UE_LOGF(LogSubmitTool, Error, "Headless -validate: exit requested before validation completed.");
			ExitCode = EValidateExitCode::SessionError;
			Verdict = TEXT("SESSION_ERRORED");
			break;
		}

		if (!bValidationStarted)
		{
			// WaitingUserInput is reached once the CL data is fetched and validators can run.
			if (State == ESubmitToolAppState::WaitingUserInput)
			{
				UE_LOGF(LogSubmitTool, Display, "Headless -validate: CL ready, starting validation.");
				EventStream.Emit(FHeadlessEventStream::MakeEvent(TEXT("validation_start")));
				ModelInterface->ValidateChangelist();
				bValidationStarted = true;
			}
		}
		else if (bQueueFinished || !ModelInterface->IsValidationRunningOrQueued())
		{
			// bQueueFinished is the normal signal, but FTasksService only broadcasts it on a
			// running->idle transition. If ValidateChangelist queued nothing - an already-green
			// re-run (incremental cache), every validator Not_Applicable, or a stream with no
			// validators - that transition never happens, so also treat "nothing running or
			// queued" as done. Otherwise a genuinely green CL would spin to the 2h timeout.
			break;
		}

		if (FPlatformTime::Seconds() - StartTime > TimeoutSeconds)
		{
			UE_LOGF(LogSubmitTool, Error, "Headless -validate: timed out after %.0fs.", TimeoutSeconds);
			ModelInterface->CancelValidations();
			ExitCode = EValidateExitCode::Timeout;
			Verdict = TEXT("TIMEOUT");
			break;
		}

		EndFrame();
	}

	// The GUI does this on focus gain; headless never regains focus and would report a stale green.
	if (ExitCode == EValidateExitCode::Passed)
	{
		ModelInterface->CheckForFileEdits();
	}

	// Unsubscribe the validator callbacks BEFORE teardown: Dispose()'s cancellations rebroadcast
	// task-finished for every task, which would land teardown noise in the stream after the result
	// event and break the "last line is the result" contract. OnStateChanged stays subscribed
	// through the submit phase (so those transitions are captured) and is removed just before the
	// result event below.
	ModelInterface->RemoveValidationFinishedCallback(QueueFinishedHandle);
	ModelInterface->RemoveSingleValidatorFinishedCallback(SingleFinishedHandle);

	// Tallied even on timeout/session error. Not-applicable/disabled are counted but not listed: on a
	// typical CL they are the majority and pure noise.
	int32 RequiredFailed = 0;
	int32 OptionalFailed = 0;
	int32 Skipped = 0;
	// Validators the -accept-failed gate must clear: anything Failed/Timeout, plus anything that would
	// get a tab in the failed-validations window (NeedsSubmitDecision).
	TArray<TPair<FString, FString>> SubmitBlockers; // (name, id)
	TArray<FString> FailedValidatorNames;
	TArray<TSharedPtr<FJsonValue>> ValidatorSummaries;
	UE_LOGF(LogSubmitTool, Display, "=== VALIDATE RESULTS ===");
	for (const TWeakPtr<const FValidatorBase>& WeakValidator : ModelInterface->GetValidators())
	{
		const TSharedPtr<const FValidatorBase> Validator = WeakValidator.Pin();
		if (!Validator.IsValid())
		{
			continue;
		}
		const EValidationStates ValidatorState = Validator->GetState();
		if (ValidatorState == EValidationStates::Not_Applicable || ValidatorState == EValidationStates::Disabled)
		{
			++Skipped;
			continue;
		}
		const bool bRequired = Validator->Definition->IsRequired;
		const bool bFailed = ValidatorState == EValidationStates::Failed || ValidatorState == EValidationStates::Timeout;
		if (bFailed)
		{
			++(bRequired ? RequiredFailed : OptionalFailed);
			FailedValidatorNames.Add(Validator->GetValidatorName());
		}
		if (bFailed || Validator->NeedsSubmitDecision())
		{
			SubmitBlockers.Emplace(Validator->GetValidatorName(), Validator->GetValidatorNameId().ToString());
		}
		UE_LOGF(LogSubmitTool, Display, "VALIDATOR: [%ls] [%ls] %ls | %ls",
			Validator->GetHasPassed() ? TEXT("PASS") : (bFailed ? TEXT("FAIL") : TEXT("----")),
			bRequired ? TEXT("required") : TEXT("optional"),
			*Validator->GetValidatorName(),
			*Validator->GetStatusText());

		TSharedRef<FJsonObject> Summary = MakeShared<FJsonObject>();
		Summary->SetStringField(TEXT("id"), Validator->GetValidatorNameId().ToString());
		Summary->SetStringField(TEXT("name"), Validator->GetValidatorName());
		Summary->SetStringField(TEXT("state"), LexValidationState(ValidatorState));
		Summary->SetBoolField(TEXT("required"), bRequired);
		ValidatorSummaries.Add(MakeShared<FJsonValueObject>(Summary));
	}

	// Derive the verdict from the SAME authoritative check the GUI's submit gate uses
	// (FModelInterface::IsCLValid -> FTasksService::GetIsRunSuccessful): every required validator
	// must have passed - which, unlike a naive Failed/Timeout count, also rejects a required
	// validator left Not_Run because an upstream dependency failed - and any optional validator
	// flagged bRequireCompleteWhenOptional must have completed. The Failed/Timeout tally above is
	// for the human-readable table only. Timeout/session-error keep the code already set in the
	// loop but now carry the same per-validator detail.
	// Sampled once here: the submit phase below re-runs CheckForFileEdits, so a later call can differ
	// and the result event would carry a verdict and a submittable flag taken from different states.
	const bool bSubmittable = ModelInterface->IsCLValid();
	if (ExitCode == EValidateExitCode::Passed)
	{
		if (!bSubmittable)
		{
			ExitCode = EValidateExitCode::RequiredFailed;
			Verdict = TEXT("VALIDATION_FAILED");
			if (RequiredFailed == 0)
			{
				UE_LOGF(LogSubmitTool, Warning, "A required validator did not pass or did not complete (see the table above); the CL is not submittable.");
			}
		}
		else if (OptionalFailed > 0)
		{
			ExitCode = EValidateExitCode::OptionalFailed;
			Verdict = TEXT("GREEN_WITH_WARNINGS");
		}
	}
	UE_LOGF(LogSubmitTool, Display, "VALIDATE_RESULT: %ls (required-failed=%d, optional-failed=%d, skipped=%d). Exit %d.",
		Verdict, RequiredFailed, OptionalFailed, Skipped, static_cast<int32>(ExitCode));

	// -auto-submit: submit when the CL is valid (exit 0/1). Required failures never reach here
	// (exit 2). Any optional validator that failed must be explicitly accepted via -accept-failed
	// (the auditable equivalent of the GUI's confirm-failed-validations checkbox). Streams in
	// hardcore lockdown need the integration flow, which stays GUI-only.
	FString SubmittedCL;
	// result.failure_reason (Lore): why -auto-submit did not submit.
	FString FailureReason;
	bool bLoreSubmitInFlight = false;
	if (LoreChangelist.IsValid())
	{
		// The push is the submit; the change request gets its own phase and deadline below.
		LoreChangelist->SetCompleteSubmitAtPush(true);
	}
	if (FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::AutoSubmit) && (ExitCode == EValidateExitCode::Passed || ExitCode == EValidateExitCode::OptionalFailed))
	{
		TArray<FString> AcceptedFailures;
		FCmdLineParameters::Get().GetValueArray(FSubmitToolCmdLine::AcceptFailed, AcceptedFailures);

		bool bEligible = true;
		for (const TPair<FString, FString>& Blocker : SubmitBlockers)
		{
			if (!AcceptedFailures.Contains(Blocker.Key) && !AcceptedFailures.Contains(Blocker.Value))
			{
				UE_LOGF(LogSubmitTool, Warning,
					"Headless -auto-submit: '%ls' requires operator confirmation and is not in -accept-failed; not submitting.",
					*Blocker.Key);
				bEligible = false;
				FailureReason = TEXT("not_accepted");
			}
		}
		// Allowlisted submitters on a hardcore-locked stream still submit directly, same as the GUI.
		if (ModelInterface->IsIntegrationRequired() && !ModelInterface->LockdownStatus.bIsAllowlisted)
		{
			UE_LOGF(LogSubmitTool, Error, "Headless -auto-submit: stream lockdown requires the integration flow; not submitting.");
			bEligible = false;
			FailureReason = TEXT("integration_required");
		}

		// Only submit from a genuinely idle/ready state. A swarm or jira request loaded with the CL
		// can still be in flight (FModelInterface::Tick moves WaitingUserInput -> P4BlockingOperation
		// while it runs), and StartSubmitProcess from there desyncs the state machine and trips a
		// check(). Give any such request a bounded chance to settle first.
		if (bEligible && FModelInterface::GetState() != ESubmitToolAppState::WaitingUserInput)
		{
			UE_LOGF(LogSubmitTool, Display, "Headless -auto-submit: waiting for blocking operations to settle before submitting...");
			const double SettleDeadline = FPlatformTime::Seconds() + SettleTimeoutSeconds;
			LastTime = FPlatformTime::Seconds();
			while (FModelInterface::GetState() != ESubmitToolAppState::WaitingUserInput
				&& FModelInterface::GetState() != ESubmitToolAppState::Errored
				&& FPlatformTime::Seconds() < SettleDeadline)
			{
				FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
				FTSTicker::GetCoreTicker().Tick(DeltaTime);
				EndFrame();
			}
			if (FModelInterface::GetState() != ESubmitToolAppState::WaitingUserInput)
			{
				UE_LOGF(LogSubmitTool, Error,
					"Headless -auto-submit: app not in a submittable state ('%ls'); not submitting.",
					LexAppState(FModelInterface::GetState()));
				bEligible = false;
				FailureReason = TEXT("not_ready");
			}
		}

		if (bEligible)
		{
			bool bSubmitDone = false;
			bool bSubmitSuccess = false;
			bool bSubmitAborted = false;
			bool bPresubmitFailed = false;
			const FDelegateHandle SubmitHandle = ModelInterface->SubmitFinishedCallback.AddLambda(
				[&bSubmitDone, &bSubmitSuccess](bool bInSuccess) { bSubmitDone = true; bSubmitSuccess = bInSuccess; });

			// A failing presubmit operation leaves the app in Submitting with NO SubmitFinishedCallback
			// (OnPresubmitOperationsComplete just logs + ResetStates), which the state check below can't
			// see. Watch the presubmit queue directly so we stop instead of burning the whole timeout.
			FDelegateHandle PresubmitHandle;
			TSharedPtr<FTasksService> PresubmitOps = ModelInterface->GetPreSubmitOperationsService().Pin();
			if (PresubmitOps.IsValid())
			{
				PresubmitHandle = PresubmitOps->OnTasksQueueFinished.Add(
					FOnTaskFinished::FDelegate::CreateLambda([&bPresubmitFailed](bool bPresubmitValid) { if (!bPresubmitValid) { bPresubmitFailed = true; } }));
			}

			EventStream.Emit(FHeadlessEventStream::MakeEvent(TEXT("submit_start")));
			UE_LOGF(LogSubmitTool, Display, "Headless -auto-submit: verdict %ls, proceeding with submission.", Verdict);
			// Same entry the GUI auto-submit path uses.
			ModelInterface->StartSubmitProcess(/*bSkipShelfDialog*/ true);

			const double SubmitStart = FPlatformTime::Seconds();
			LastTime = FPlatformTime::Seconds();
			bool bWriteWaitLogged = false;
			while (!bSubmitDone && !bPresubmitFailed)
			{
				const double Elapsed = FPlatformTime::Seconds() - SubmitStart;
				if (Elapsed >= SubmitTimeoutSeconds)
				{
					// A LoreCore commit or push cannot be cancelled; exiting under it could cut it halfway,
					// so it gets a bounded extra wait and its outcome is still reported.
					const bool bLoreWrite = ModelInterface->IsLoreSubmitInFlight();
					if (!bLoreWrite || Elapsed >= SubmitTimeoutSeconds + FLoreChangelistService::ShutdownWriteWaitSeconds)
					{
						break;
					}
					if (!bWriteWaitLogged)
					{
						bWriteWaitLogged = true;
						UE_LOGF(LogSubmitTool, Warning, "Headless -auto-submit: the submit did not finish within %.0fs; a Lore commit or push is still running, waiting up to %.0fs more for it.",
							SubmitTimeoutSeconds, FLoreChangelistService::ShutdownWriteWaitSeconds);
					}
				}
				FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
				FTSTicker::GetCoreTicker().Tick(DeltaTime);

				// A submit can also fall back to an idle/errored state without broadcasting the
				// callback; catch that too rather than waiting out the timeout.
				const ESubmitToolAppState SubmitState = FModelInterface::GetState();
				if (!bSubmitDone && (SubmitState == ESubmitToolAppState::WaitingUserInput || SubmitState == ESubmitToolAppState::Errored))
				{
					// A submit declined before Submitting leaves the state it was already in, which is not
					// an abort; the NOT_SUBMITTED path below reports it.
					if (bEnteredSubmitting)
					{
						bSubmitAborted = true;
						UE_LOGF(LogSubmitTool, Warning,
							"Headless -auto-submit: submission aborted before completion (state '%ls'); not waiting for the timeout.",
							LexAppState(SubmitState));
					}
					break;
				}

				EndFrame();
			}
			ModelInterface->SubmitFinishedCallback.Remove(SubmitHandle);
			if (PresubmitOps.IsValid())
			{
				PresubmitOps->OnTasksQueueFinished.Remove(PresubmitHandle);
			}

			FHeadlessSubmitObservation Observation;
			Observation.bEnteredSubmitting = bEnteredSubmitting;
			Observation.bSubmitDone = bSubmitDone;
			Observation.bSubmitSuccess = bSubmitSuccess;
			Observation.bSubmitAborted = bSubmitAborted;
			Observation.bPresubmitFailed = bPresubmitFailed;
			Observation.bLoreSubmitInFlight = ModelInterface->IsLoreSubmitInFlight();
			Observation.bLorePushed = LoreChangelist.IsValid() && LoreChangelist->GetLastSubmitResult().bPushed;
			Observation.bLoreMode = LoreChangelist.IsValid();
			Observation.bLoreCommitOnly = LoreChangelist.IsValid() && !ModelInterface->GetLorePushOnSubmit();
			Observation.LoreFailure = LoreChangelist.IsValid() ? LoreChangelist->GetLastSubmitResult().Failure : ELoreSubmitFailure::None;
			bLoreSubmitInFlight = Observation.bLoreSubmitInFlight;
			FReviewOutcome SubmitReviewOutcome;
			if (LoreChangelist.IsValid() && Observation.bLorePushed && LoreChangelist->IsReviewPhaseInFlight())
			{
				const TSharedPtr<IReviewService> PhaseReviewer = ModelInterface->GetServiceProvider()->GetService<IReviewService>();
				const double ReviewDeadlineSeconds = FHeadlessSubmitOutcomeMapper::GetReviewPhaseDeadlineSeconds(
					ModelInterface->GetParameters().LoreParameters.RequestTimeoutSeconds,
					FCrowdReviewService::GetMaxRequestsPerCreate(ModelInterface->GetParameters().LoreParameters.bUpdateReviewOnResubmit, PhaseReviewer.IsValid() ? PhaseReviewer->GetUsersInSwarmTag().Num() : 0));
				UE_LOGF(LogSubmitTool, Display, "Headless -auto-submit: revision %ls is pushed; creating its change request (up to %.0fs).",
					*LoreChangelist->GetLastSubmitResult().Revision, ReviewDeadlineSeconds);
				const double ReviewStart = FPlatformTime::Seconds();
				LastTime = FPlatformTime::Seconds();
				while (LoreChangelist->IsReviewPhaseInFlight() && FPlatformTime::Seconds() - ReviewStart < ReviewDeadlineSeconds)
				{
					FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
					FTSTicker::GetCoreTicker().Tick(DeltaTime);
					EndFrame();
				}
				if (LoreChangelist->IsReviewPhaseInFlight())
				{
					bReviewPhaseTimedOut = true;
					UE_LOGF(LogSubmitTool, Error, "Headless -auto-submit: the change request was not created within %.0fs; cancelling its requests.", ReviewDeadlineSeconds);
					if (const TSharedPtr<IReviewService> PhaseReviewService = ModelInterface->GetServiceProvider()->GetService<IReviewService>())
					{
						PhaseReviewService->CancelOperations();
					}
				}
			}
			// After the change request: its id is one of the subjects. Also after a -commit-only commit.
			if (LoreChangelist.IsValid() && LoreChangelist->IsAttributePhaseInFlight())
			{
				const FLoreParameters& LoreParameters = ModelInterface->GetParameters().LoreParameters;
				const double AttributeDeadlineSeconds = FLoreAttributeService::GetMaxDurationSeconds(LoreParameters.RequestTimeoutSeconds, LoreParameters.AttributeMaxAttempts,
					LoreParameters.bWriteTagAttributesOnChangeRequest ? 2 : 1);
				UE_LOGF(LogSubmitTool, Display, "Headless -auto-submit: recording the tags as attributes (up to %.0fs).", AttributeDeadlineSeconds);
				const double AttributeStart = FPlatformTime::Seconds();
				LastTime = FPlatformTime::Seconds();
				while (LoreChangelist->IsAttributePhaseInFlight() && FPlatformTime::Seconds() - AttributeStart < AttributeDeadlineSeconds)
				{
					FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
					FTSTicker::GetCoreTicker().Tick(DeltaTime);
					EndFrame();
				}
				if (LoreChangelist->IsAttributePhaseInFlight())
				{
					bAttributePhaseTimedOut = true;
					UE_LOGF(LogSubmitTool, Warning, "Headless -auto-submit: the tag attributes were not recorded within %.0fs; cancelling their requests.", AttributeDeadlineSeconds);
					if (const TSharedPtr<FLoreAttributeService> PhaseAttributeService = ModelInterface->GetServiceProvider()->GetService<FLoreAttributeService>())
					{
						PhaseAttributeService->CancelOperations();
					}
				}
			}
			if (Observation.IsSubmitted())
			{
				// The submitted CL number is the RENUMBERED post-submit change, published as
				// $(SubmittedCL). GetCLID() would report the stale pending number, so if the
				// substitution is unresolved, omit submitted_cl rather than emit a wrong value.
				// OnSubmitOperationComplete publishes "0" when p4 reported no submittedChange, so a
				// resolved substitution is not by itself a usable CL number.
				SubmittedCL = FConfiguration::Substitute(TEXT("$(SubmittedCL)"));
				if (Observation.bLorePushed)
				{
					// The pushed revision itself, also when the submit callback did not publish it.
					SubmittedCL = LoreChangelist->GetLastSubmitResult().Revision;
				}
				const bool bIsLoreRevision = ModelInterface->IsLoreMode() && FCmdLineParameters::IsLoreRevisionId(SubmittedCL);
				if (!bIsLoreRevision && (!SubmittedCL.IsNumeric() || SubmittedCL == TEXT("0")))
				{
					UE_LOGF(LogSubmitTool, Warning, "Headless -auto-submit: submitted, but the renumbered CL could not be resolved; omitting submitted_cl.");
					SubmittedCL.Reset();
				}
				const TSharedPtr<IReviewService> SubmitReviewService = ModelInterface->IsLoreMode() ? ModelInterface->GetServiceProvider()->GetService<IReviewService>() : nullptr;
				SubmitReviewOutcome = SubmitReviewService.IsValid() ? SubmitReviewService->GetLastOutcome() : FReviewOutcome();
				Observation.bReviewAttempted = SubmitReviewOutcome.bAttempted;
				Observation.bReviewSucceeded = SubmitReviewOutcome.bSucceeded;
			}

			const FHeadlessSubmitOutcome Outcome = FHeadlessSubmitOutcomeMapper::Map(Observation);
			ExitCode = Outcome.ExitCode;
			Verdict = Outcome.Verdict;
			FailureReason = FHeadlessSubmitOutcomeMapper::GetSubmitFailureReason(Observation);
			switch (ExitCode)
			{
			case EValidateExitCode::ReviewFailed:
				UE_LOGF(LogSubmitTool, Error, "VALIDATE_RESULT: SUBMITTED_REVIEW_FAILED revision %ls; create the change request by hand: %ls. Exit 8.",
					*SubmittedCL, *SubmitReviewOutcome.FallbackCreateUrl);
				break;
			case EValidateExitCode::Passed:
				if (!Observation.IsSubmitted())
				{
					UE_LOGF(LogSubmitTool, Display, "VALIDATE_RESULT: COMMITTED revision %ls locally, not pushed (-%ls). Exit 0.",
						*ModelInterface->GetLoreUnpushedRevision(), *FSubmitToolCmdLine::CommitOnly);
					break;
				}
				UE_LOGF(LogSubmitTool, Display, "VALIDATE_RESULT: SUBMITTED%ls. Exit 0.",
					SubmittedCL.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" CL %ls"), *SubmittedCL));
				break;
			case EValidateExitCode::NotSubmitted:
				// StartSubmitProcess declined before ever entering Submitting (a submit-time gate such
				// as incompatible files or an unaccepted confirm). Nothing was submitted.
				FailureReason = ModelInterface->GetLastLoreSubmitRefusal().IsEmpty() ? TEXT("declined") : TEXT("submit_refused");
				UE_LOGF(LogSubmitTool, Warning, "VALIDATE_RESULT: NOT_SUBMITTED - submission declined before it started (see reasons above). Exit 6.");
				break;
			default:
				if (bLoreSubmitInFlight)
				{
					UE_LOGF(LogSubmitTool, Error, "Headless -auto-submit: a Lore commit or push is still running; its outcome is not reported here. Check 'lore status' and the branch on the remote.");
				}
				UE_LOGF(LogSubmitTool, Error, "VALIDATE_RESULT: %ls - see errors above. Exit 5.", Verdict);
				break;
			}
		}
		else if (FModelInterface::GetState() == ESubmitToolAppState::Errored)
		{
			ExitCode = EValidateExitCode::SessionError;
			Verdict = TEXT("SESSION_ERRORED");
			UE_LOGF(LogSubmitTool, Error, "VALIDATE_RESULT: SESSION_ERRORED - the app errored before submission. Exit 3.");
		}
		else
		{
			// Distinct from Passed so an exit-code-only caller can't mistake a declined submit
			// (integration required, a blocker not in -accept-failed, or the app never settled) for
			// a completed one: under -auto-submit, exit 0 then means SUBMITTED and nothing else.
			ExitCode = EValidateExitCode::NotSubmitted;
			Verdict = TEXT("NOT_SUBMITTED");
			UE_LOGF(LogSubmitTool, Warning, "VALIDATE_RESULT: NOT_SUBMITTED - validation passed but -auto-submit did not submit (see reasons above). Exit 6.");
		}
	}

	FModelInterface::OnStateChanged.Remove(StateChangedHandle);

	{
		// One-line human/LLM recap alongside the structured fields, so a consumer can act on the
		// last line alone without joining the per-validator events.
		const FString FailedNames = FString::Join(FailedValidatorNames, TEXT(", "));
		FString Summary = FString::Printf(TEXT("%ls (exit %d): %d required + %d optional validator(s) failed, %d skipped"),
			Verdict, static_cast<int32>(ExitCode), RequiredFailed, OptionalFailed, Skipped);
		if (!FailedNames.IsEmpty())
		{
			Summary += FString::Printf(TEXT(" [%ls]"), *FailedNames);
		}
		if (!SubmittedCL.IsEmpty())
		{
			Summary += FString::Printf(TEXT("; submitted as CL %ls"), *SubmittedCL);
		}
		else if (!ModelInterface->GetLoreUnpushedRevision().IsEmpty())
		{
			Summary += FString::Printf(TEXT("; revision %ls is committed locally, not pushed"), *ModelInterface->GetLoreUnpushedRevision());
		}
		const bool bLorePushed = LoreChangelist.IsValid() && LoreChangelist->GetLastSubmitResult().bPushed;
		if (bLorePushed && LoreChangelist->GetLastSubmitPushesEarlierRevisions())
		{
			Summary += TEXT("; the push also published earlier local revisions");
		}
		if (LoreChangelist.IsValid() && !LoreChangelist->GetLastSubmitResult().Warnings.IsEmpty())
		{
			Summary += FString::Printf(TEXT("; %d submit warning(s)"), LoreChangelist->GetLastSubmitResult().Warnings.Num());
		}
		const TSharedPtr<FLoreAttributeService> AttributeService = LoreChangelist.IsValid() ? ModelInterface->GetServiceProvider()->GetService<FLoreAttributeService>() : nullptr;
		const FLoreAttributeOutcome AttributeOutcome = AttributeService.IsValid() ? AttributeService->GetLastOutcome() : FLoreAttributeOutcome();
		if (AttributeOutcome.bAttempted && !AttributeOutcome.IsSuccess())
		{
			Summary += TEXT("; the tags were not recorded as attributes");
		}

		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("result"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("cl"), CLId);
		Event->SetStringField(TEXT("provider"), ProviderName);
		Event->SetStringField(TEXT("stream"), ModelInterface->GetCurrentStream());
		Event->SetStringField(TEXT("verdict"), Verdict);
		Event->SetNumberField(TEXT("exit_code"), static_cast<int32>(ExitCode));
		// Authoritative "is this CL OK to submit" for an agent - the same required-validators-passed
		// check the GUI's submit button uses. Independent of whether -auto-submit actually submitted.
		Event->SetBoolField(TEXT("submittable"), bSubmittable);
		Event->SetStringField(TEXT("summary"), Summary);
		Event->SetNumberField(TEXT("required_failed"), RequiredFailed);
		Event->SetNumberField(TEXT("optional_failed"), OptionalFailed);
		Event->SetNumberField(TEXT("skipped"), Skipped);
		if (!SubmittedCL.IsEmpty())
		{
			Event->SetStringField(TEXT("submitted_cl"), SubmittedCL);
		}
		{
			// Only a revision that did not reach the remote: a pushed one is on the branch already.
			const FString CommittedRevision = ModelInterface->GetLoreUnpushedRevision();
			if (SubmittedCL.IsEmpty() && !CommittedRevision.IsEmpty())
			{
				Event->SetStringField(TEXT("committed_revision"), CommittedRevision);
			}
			if (bLoreSubmitInFlight)
			{
				Event->SetBoolField(TEXT("submit_in_flight"), true);
			}
		}
		if (ModelInterface->IsLoreMode())
		{
			const FLoreOfficialBranch Applied = ModelInterface->GetLoreOfficialBranch();
			HeadlessValidatePrivate::SetOfficialBranchFields(Event, Applied.bAttempted || !SessionOfficial.bAttempted ? Applied : SessionOfficial);
		}
		if (bLorePushed)
		{
			Event->SetStringField(TEXT("pushed_revision"), LoreChangelist->GetLastSubmitResult().Revision);
			Event->SetBoolField(TEXT("earlier_revisions_pushed"), LoreChangelist->GetLastSubmitPushesEarlierRevisions());
			Event->SetStringField(TEXT("remote_head_before_push"), LoreChangelist->GetLastSubmitRemoteHead());
		}
		if (LoreChangelist.IsValid())
		{
			if (!FailureReason.IsEmpty() && (ExitCode == EValidateExitCode::NotSubmitted || ExitCode == EValidateExitCode::SubmitFailed))
			{
				Event->SetStringField(TEXT("failure_reason"), FailureReason);
			}
			if (!LoreChangelist->GetLastSubmitResult().Warnings.IsEmpty())
			{
				TArray<TSharedPtr<FJsonValue>> Warnings;
				for (const FString& Warning : LoreChangelist->GetLastSubmitResult().Warnings)
				{
					Warnings.Add(MakeShared<FJsonValueString>(Warning));
				}
				Event->SetArrayField(TEXT("submit_warnings"), Warnings);
			}
		}
		Event->SetArrayField(TEXT("validators"), ValidatorSummaries);

		{
			TArray<TSharedPtr<FJsonValue>> Files;
			const TArray<FSCFileRef>& FilesInCL = ModelInterface->GetFilesInCL();
			if (FHeadlessSubmitOutcomeMapper::BuildResultFiles(FilesInCL, MaxResultFiles, Files))
			{
				Event->SetBoolField(TEXT("files_truncated"), true);
				Event->SetNumberField(TEXT("files_total"), FilesInCL.Num());
			}
			Event->SetArrayField(TEXT("files"), Files);
		}

		const TSharedPtr<IReviewService> ReviewService = ModelInterface->GetServiceProvider()->GetService<IReviewService>();
		const FReviewOutcome ReviewOutcome = ReviewService.IsValid() ? ReviewService->GetLastOutcome() : FReviewOutcome();
		if (ReviewOutcome.bAttempted)
		{
			TSharedRef<FJsonObject> ReviewObject = MakeShared<FJsonObject>();
			ReviewObject->SetBoolField(TEXT("succeeded"), ReviewOutcome.bSucceeded);
			ReviewObject->SetBoolField(TEXT("reused"), ReviewOutcome.bReused);
			ReviewObject->SetStringField(TEXT("id"), ReviewOutcome.Id);
			ReviewObject->SetStringField(TEXT("url"), ReviewOutcome.Url);
			ReviewObject->SetStringField(TEXT("create_url"), ReviewOutcome.FallbackCreateUrl);
			ReviewObject->SetStringField(TEXT("error"), ReviewOutcome.ErrorMessage);
			if (bReviewPhaseTimedOut)
			{
				ReviewObject->SetBoolField(TEXT("timed_out"), true);
			}
			Event->SetObjectField(TEXT("review"), ReviewObject);
		}
		if (AttributeOutcome.bAttempted)
		{
			Event->SetObjectField(TEXT("attributes"), FHeadlessSubmitOutcomeMapper::BuildResultAttributes(AttributeOutcome, bAttributePhaseTimedOut));
		}
		EventStream.Emit(Event);
	}

	// Drain in-flight HTTP while the services its callbacks capture are still alive: a
	// Preflight fetch response landing during the post-Dispose telemetry flush executes a
	// callback over dead services (crashed the first smoke test and ate the exit code).
	// FullFlush, not Shutdown: Shutdown asserts on still-bound delegates by design.
	FHttpModule::Get().GetHttpManager().Flush(EHttpFlushReason::FullFlush);

	// Held across Dispose: task cancellation in there emits telemetry, and the provider is gone after.
	TSharedPtr<ITelemetryService> TelemetryService = ModelInterface->GetServiceProvider()->GetService<ITelemetryService>();
	if (TelemetryService.IsValid())
	{
		TelemetryService->Exit();
	}
	ModelInterface->Dispose();
	ModelInterface->WaitForSCCDrain();
	if (LoreChangelist.IsValid())
	{
		// The forced exit below skips every destructor: cancel change request requests and let a running
		// LoreCore write finish (bounded) before the SDK is shut down.
		if (const TSharedPtr<IReviewService> ExitReviewService = ModelInterface->GetServiceProvider()->GetService<IReviewService>())
		{
			ExitReviewService->CancelOperations();
		}
		const double WriteWaitStart = FPlatformTime::Seconds();
		if (ModelInterface->IsLoreSubmitInFlight())
		{
			UE_LOGF(LogSubmitTool, Warning, "Headless: a Lore commit or push is still running; waiting up to %.0fs before exiting.", FLoreChangelistService::ShutdownWriteWaitSeconds);
		}
		while ((ModelInterface->IsLoreSubmitInFlight() || LoreChangelist->HasP4OperationsRunning())
			&& FPlatformTime::Seconds() - WriteWaitStart < FLoreChangelistService::ShutdownWriteWaitSeconds)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(DeltaTime);
			EndFrame();
		}
		if (LoreChangelist->HasP4OperationsRunning())
		{
			UE_LOGF(LogSubmitTool, Warning, "Headless: a Lore operation is still running after %.0fs; exiting without it.", FLoreChangelistService::ShutdownWriteWaitSeconds);
			FLoreRuntime::NoteAbandonedOperation();
		}
		// After the wait: a push that lands during it starts an attribute write too.
		if (const TSharedPtr<FLoreAttributeService> ExitAttributeService = ModelInterface->GetServiceProvider()->GetService<FLoreAttributeService>())
		{
			ExitAttributeService->CancelOperations();
		}
		FLoreRuntime::Shutdown();
	}
	if (TelemetryService.IsValid())
	{
		TelemetryService->BlockFlush(5.f);
	}

	// The forced exit delivers the code on the platforms whose RequestExitWithStatus honours it; the
	// return below covers the others.
	GLog->Flush();
	FPlatformMisc::RequestExitWithStatus(/*Force*/ true, static_cast<uint8>(ExitCode));
	return static_cast<int32>(ExitCode);
}
