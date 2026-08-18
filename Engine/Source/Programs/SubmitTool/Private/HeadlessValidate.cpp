// Copyright Epic Games, Inc. All Rights Reserved.

#include "HeadlessValidate.h"

#include "Async/TaskGraphInterfaces.h"
#include "CommandLine/CmdLineParameters.h"
#include "Configuration/Configuration.h"
#include "Containers/StringConv.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Internationalization/Regex.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/ITelemetryService.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Logic/Validators/ValidatorDefinition.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Models/ModelInterface.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Stats/StatsSystem.h"

// -validate support: machine-readable JSON Lines event stream (-events-file=<path>). One JSON
// object per line, flushed per event, so an agent can tail it live or read it whole at exit.
// Lines are UTF-8 JSONL and carry an envelope of {event, seq, utc}; `seq` is a 0-based counter
// stamped at emit time. The stream opens with "session_start" and ends with "result".
//
// Schema (schema_version 1). Envelope on every event: {event, seq, utc(ISO-8601 Z)}.
//   session_start      + {schema_version, tool, mode, cl, state}
//   session_state      + {from, to}                    app-state transition
//   validation_start   + {}
//   validator_finished + {id, name, state, required, duration_s, errors[], warnings[]}
//   submit_start       + {}                            only with -auto-submit
//   result             + {schema_version, cl, stream, verdict, exit_code, submittable,
//                         summary, required_failed, optional_failed, skipped,
//                         submitted_cl?, validators[]}
//
// `state` on validator_finished and result.validators[] is the validator status; session_start's
// `state` and session_state's `from`/`to` are app states, drawn from a different set of values.
// `required` mirrors the validator's IsRequired flag, which is narrower than what gates submission:
// an optional validator marked bRequireCompleteWhenOptional also blocks it. Read `submittable`
// (result) for that. `verdict`
// is one of GREEN | GREEN_WITH_WARNINGS | VALIDATION_FAILED | SESSION_ERRORED | TIMEOUT |
// SUBMITTED | SUBMIT_FAILED | SUBMIT_TIMEOUT | NOT_SUBMITTED. `exit_code` is 0-6; more than one
// verdict can map to the same code, so read `verdict` when the distinction matters.
// result.validators[] lists {id, name, state, required}; not-applicable and disabled validators are
// omitted from it and counted in `skipped` instead. The actionable findings live
// on each validator's validator_finished event. Each finding in errors[]/warnings[] is
// {file, line, severity, category?, text} - decomposed from the validator's canonical
// "<path>(<line>): <severity>: [<category>: ]<text>" message so consumers never regex the log;
// a message that doesn't match falls back to {text}. `category` is heuristic: a message whose text
// begins with a "word: " token can report that token as the category. `summary` (result) is a
// one-line recap.
class FHeadlessEventStream
{
public:
	explicit FHeadlessEventStream(const FString& InPath)
	{
		if (!InPath.IsEmpty())
		{
			Writer.Reset(IFileManager::Get().CreateFileWriter(*InPath, FILEWRITE_AllowRead));
			if (!Writer.IsValid())
			{
				UE_LOGF(LogSubmitTool, Error, "Headless -validate: could not open events file '%ls'.", *InPath);
				bOpenFailed = true;
			}
		}
	}

	bool HasOpenFailed() const { return bOpenFailed; }

	void Emit(const TSharedRef<FJsonObject>& Event)
	{
		if (!Writer.IsValid())
		{
			return;
		}
		// Monotonic, gap-free sequence stamped at emit time: lets a consumer order events, detect a
		// truncated stream, and dedup on replay without relying on timestamps (which can tie).
		Event->SetNumberField(TEXT("seq"), static_cast<double>(Sequence++));
		FString Line;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> JsonWriter =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
		FJsonSerializer::Serialize(Event, JsonWriter);
		Line.AppendChar(TEXT('\n'));
		const auto Utf8 = StringCast<UTF8CHAR>(*Line);
		Writer->Serialize(const_cast<UTF8CHAR*>(Utf8.Get()), Utf8.Length());
		Writer->Flush();
	}

	static TSharedRef<FJsonObject> MakeEvent(const TCHAR* Type)
	{
		TSharedRef<FJsonObject> Event = MakeShared<FJsonObject>();
		Event->SetStringField(TEXT("event"), Type);
		Event->SetStringField(TEXT("utc"), FDateTime::UtcNow().ToIso8601());
		return Event;
	}

	static TSharedRef<FJsonObject> ParseMessage(const FString& InMessage)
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

private:
	TUniquePtr<FArchive> Writer;
	int64 Sequence = 0;
	bool bOpenFailed = false;
};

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

enum class EValidateExitCode : int32
{
	Passed         = 0,
	OptionalFailed = 1,
	RequiredFailed = 2,
	SessionError   = 3,
	Timeout        = 4,
	SubmitFailed   = 5,
	NotSubmitted   = 6,
};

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
				Values.Add(MakeShared<FJsonValueObject>(FHeadlessEventStream::ParseMessage(Message)));
			}
		}
		Event->SetArrayField(Field, Values);
	};
	AddMessages(TEXT("errors"), InValidator.GetErrorMessages());
	AddMessages(TEXT("warnings"), InValidator.GetWarningMessages());
	return Event;
}

// Drives the model with no Slate application. Validators, their incremental caching, and their
// LogValidators output are identical to a GUI session - only the driver differs - so existing
// log tooling works unchanged on a headless run's -abslog. Returns an EValidateExitCode.
int32 HeadlessValidateLoop(FModelInterface* ModelInterface)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(HeadlessValidateLoop);

	FString EventsFilePath;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::EventsFile, EventsFilePath);
	FHeadlessEventStream EventStream(EventsFilePath);

	FString CLId;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::P4ChangeList, CLId);

	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("session_start"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("tool"), TEXT("SubmitTool"));
		Event->SetStringField(TEXT("mode"), TEXT("validate"));
		Event->SetStringField(TEXT("cl"), CLId);
		Event->SetStringField(TEXT("state"), LexAppState(FModelInterface::GetState()));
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
		else if (bQueueFinished || !ModelInterface->IsValidationRunning())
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
	// prompt for confirmation (GetShowPopupWhenFailed && !passed, which includes Not_Run).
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
		if (bFailed || (Validator->GetShowPopupWhenFailed() && !Validator->GetHasPassed()))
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
			}
		}
		// Allowlisted submitters on a hardcore-locked stream still submit directly, same as the GUI.
		if (ModelInterface->IsIntegrationRequired() && !ModelInterface->LockdownStatus.bIsAllowlisted)
		{
			UE_LOGF(LogSubmitTool, Error, "Headless -auto-submit: stream lockdown requires the integration flow; not submitting.");
			bEligible = false;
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
			while (!bSubmitDone && !bPresubmitFailed && FPlatformTime::Seconds() - SubmitStart < SubmitTimeoutSeconds)
			{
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

			if (bSubmitDone && bSubmitSuccess)
			{
				// The submitted CL number is the RENUMBERED post-submit change, published as
				// $(SubmittedCL). GetCLID() would report the stale pending number, so if the
				// substitution is unresolved, omit submitted_cl rather than emit a wrong value.
				// OnSubmitOperationComplete publishes "0" when p4 reported no submittedChange, so a
				// resolved substitution is not by itself a usable CL number.
				SubmittedCL = FConfiguration::Substitute(TEXT("$(SubmittedCL)"));
				if (!SubmittedCL.IsNumeric() || SubmittedCL == TEXT("0"))
				{
					UE_LOGF(LogSubmitTool, Warning, "Headless -auto-submit: submitted, but the renumbered CL could not be resolved; omitting submitted_cl.");
					SubmittedCL.Reset();
				}
				ExitCode = EValidateExitCode::Passed;
				Verdict = TEXT("SUBMITTED");
				UE_LOGF(LogSubmitTool, Display, "VALIDATE_RESULT: SUBMITTED%ls. Exit 0.",
					SubmittedCL.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" CL %ls"), *SubmittedCL));
			}
			else if (!bEnteredSubmitting)
			{
				// StartSubmitProcess declined before ever entering Submitting (a submit-time gate such
				// as incompatible files or an unaccepted confirm). Nothing was submitted, so report a
				// deliberate decline, not a failure.
				ExitCode = EValidateExitCode::NotSubmitted;
				Verdict = TEXT("NOT_SUBMITTED");
				UE_LOGF(LogSubmitTool, Warning, "VALIDATE_RESULT: NOT_SUBMITTED - submission declined before it started (see reasons above). Exit 6.");
			}
			else
			{
				ExitCode = EValidateExitCode::SubmitFailed;
				// Only a genuinely unfinished wait is SUBMIT_TIMEOUT; a presubmit failure or an
				// idle/errored fallback after Submitting began is a failure.
				Verdict = (bSubmitDone || bSubmitAborted || bPresubmitFailed) ? TEXT("SUBMIT_FAILED") : TEXT("SUBMIT_TIMEOUT");
				UE_LOGF(LogSubmitTool, Error, "VALIDATE_RESULT: %ls - see errors above. Exit 5.", Verdict);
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

		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("result"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("cl"), CLId);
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
		Event->SetArrayField(TEXT("validators"), ValidatorSummaries);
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
