// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HeadlessEvents.h"

#include "Algo/Transform.h"
#include "HeadlessEventStream.h"
#include "Internationalization/Regex.h"
#include "Logic/Services/Interfaces/IDialogService.h"
#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/TasksService.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Logic/Validators/ValidatorDefinition.h"
#include "Misc/Paths.h"
#include "Models/ModelInterface.h"

namespace HeadlessEvents
{
	TArray<TSharedPtr<FJsonValue>> MakeLogValues(const TArray<FValidatorLogCapture::FLine>& InLines)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FValidatorLogCapture::FLine& Line : InLines)
		{
			TSharedRef<FJsonObject> Value = MakeShared<FJsonObject>();
			Value->SetStringField(TEXT("level"), FString(ToString(Line.Verbosity)).ToLower());
			Value->SetStringField(TEXT("text"), StripMessageTags(Line.Text));
			Values.Add(MakeShared<FJsonValueObject>(Value));
		}
		return Values;
	}

	// Validators prefix messages with "[Tag] " tags, e.g. "[Review] <file>(<line>): error: ..." or, for a
	// RunExecutable process, "[Validator Name] [#2|RunUAT.bat] <file>(<line>): warning: ...". Strips every
	// leading tag; keeps the original when nothing follows the tags, rather than an empty message.
	FString StripMessageTags(const FString& InMessage)
	{
		FString Message = InMessage;
		int32 CloseBracket = INDEX_NONE;
		while (Message.StartsWith(TEXT("[")) && Message.FindChar(TEXT(']'), CloseBracket))
		{
			FString Remainder = Message.RightChop(CloseBracket + 1);
			Remainder.TrimStartInline();
			if (Remainder.IsEmpty())
			{
				break;
			}
			Message = MoveTemp(Remainder);
		}
		return Message;
	}

	TSharedRef<FJsonObject> ParseValidatorMessage(const FString& InMessage)
	{
		TSharedRef<FJsonObject> Msg = MakeShared<FJsonObject>();
		const FString Message = StripMessageTags(InMessage);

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

	const TCHAR* LexValidationState(EValidationStates InState)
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

	const TCHAR* LexFailureReason(EFailureReason InReason)
	{
		switch (InReason)
		{
		case EFailureReason::None:               return TEXT("none");
		case EFailureReason::InvalidSetup:       return TEXT("invalid_setup");
		case EFailureReason::OutOfMemory:        return TEXT("out_of_memory");
		case EFailureReason::SkippedOOM:         return TEXT("skipped_oom");
		case EFailureReason::Cancelled:          return TEXT("cancelled");
		case EFailureReason::InvalidExitCode:    return TEXT("invalid_exit_code");
		case EFailureReason::Errors:             return TEXT("errors");
		case EFailureReason::UnspecifiedFailure: return TEXT("unspecified");
		case EFailureReason::NoResult:           return TEXT("no_result");
		}
		return TEXT("unknown");
	}

	const TCHAR* LexAppState(ESubmitToolAppState InState)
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

	const TCHAR* LexInputRequestKind(EInputRequestKind InKind)
	{
		switch (InKind)
		{
		case EInputRequestKind::Confirm: return TEXT("confirm");
		case EInputRequestKind::Choice:  return TEXT("choice");
		case EInputRequestKind::Action:  return TEXT("action");
		}
		return TEXT("unknown");
	}

	/** A JSON array of the values as strings. */

	TSharedRef<FJsonObject> MakeInputRequestEvent(const FInputRequest& InRequest)
	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("input_request"));
		Event->SetStringField(TEXT("id"), InRequest.Id);
		Event->SetStringField(TEXT("kind"), LexInputRequestKind(InRequest.Kind));
		Event->SetStringField(TEXT("prompt"), InRequest.Prompt);
		Event->SetArrayField(TEXT("options"), MakeStringArray(InRequest.Options));
		if (InRequest.Kind == EInputRequestKind::Action)
		{
			Event->SetStringField(TEXT("blocks"), InRequest.Id);
		}
		if (!InRequest.Url.IsEmpty())
		{
			Event->SetStringField(TEXT("url"), InRequest.Url);
		}
		return Event;
	}

	const TCHAR* LexSubmitOutcome(ESubmitOutcome InOutcome)
	{
		switch (InOutcome)
		{
		case ESubmitOutcome::Submitted:	return TEXT("submitted");
		case ESubmitOutcome::DryRun:	return TEXT("dry_run");
		default:						return TEXT("failed");
		}
	}

	/** The fields of a preflight_status event, without the envelope, so two answers can be compared. */
	TSharedRef<FJsonObject> MakePreflightStatusFields(const FPreflightData& InPreflight, const FString& InHordeAddress)
	{
		int32 StepsDone = 0;
		int32 StepsTotal = 0;
		TArray<TSharedPtr<FJsonValue>> Running;
		TArray<TSharedPtr<FJsonValue>> Failed;
		for (const FPFBatch& Batch : InPreflight.Batches)
		{
			for (const FPFStep& Step : Batch.Steps)
			{
				if (!Step.RetryByUser.IsEmpty())
				{
					continue;
				}
				++StepsTotal;
				const EPreflightState StepState = ParsePreflightEnum<EPreflightState>(Step.State);
				if (StepState == EPreflightState::Completed || StepState == EPreflightState::Skipped)
				{
					++StepsDone;
				}
				else if (StepState == EPreflightState::Running)
				{
					Running.Add(MakeShared<FJsonValueString>(Step.Name));
				}
				if (ParsePreflightEnum<EPreflightOutcome>(Step.Outcome) == EPreflightOutcome::Failure)
				{
					Failed.Add(MakeShared<FJsonValueString>(Step.Name));
				}
			}
		}

		const bool bCompleted = InPreflight.CachedResults.State == EPreflightState::Completed;
		TSharedRef<FJsonObject> Fields = MakeShared<FJsonObject>();
		Fields->SetStringField(TEXT("id"), InPreflight.ID);
		Fields->SetStringField(TEXT("url"), FString::Printf(TEXT("%sjob/%s"), *InHordeAddress, *InPreflight.ID));
		Fields->SetStringField(TEXT("template"), InPreflight.TemplateId);
		Fields->SetStringField(TEXT("state"), bCompleted ? TEXT("completed") : TEXT("running"));
		if (bCompleted)
		{
			Fields->SetStringField(TEXT("outcome"), StaticEnum<EPreflightOutcome>()->GetNameStringByValue(static_cast<int64>(InPreflight.CachedResults.Outcome == EPreflightOutcome::Success && !InPreflight.CachedResults.WasSuccessful() ? EPreflightOutcome::Failure : InPreflight.CachedResults.Outcome)).ToLower());
		}
		Fields->SetNumberField(TEXT("steps_done"), StepsDone);
		Fields->SetNumberField(TEXT("steps_total"), StepsTotal);
		Fields->SetArrayField(TEXT("running"), Running);
		Fields->SetArrayField(TEXT("failed"), Failed);
		return Fields;
	}

	TSharedRef<FJsonObject> MakeValidatorEvent(const FValidatorBase& InValidator, FValidatorLogCapture* InLog)
	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("validator_finished"));
		Event->SetStringField(TEXT("id"), InValidator.GetValidatorNameId().ToString());
		Event->SetStringField(TEXT("name"), InValidator.GetValidatorName());
		Event->SetStringField(TEXT("state"), LexValidationState(InValidator.GetState()));
		Event->SetBoolField(TEXT("required"), InValidator.Definition->IsRequired);
		Event->SetNumberField(TEXT("duration_s"), InValidator.GetRunTime());
		if (InValidator.GetState() == EValidationStates::Failed)
		{
			Event->SetStringField(TEXT("failure_reason"), LexFailureReason(InValidator.GetFailureReason()));
		}
		TArray<FString> Details;
		for (const FString& Detail : InValidator.GetFailureDetailMessages())
		{
			Details.AddUnique(Detail);
		}
		const auto AddMessages = [&Event, &Details](const TCHAR* Field, const TArray<FString>& Messages)
		{
			TArray<TSharedPtr<FJsonValue>> Values;
			TSet<FString> Seen;
			for (const FString& Message : Messages)
			{
				bool bAlreadySeen = false;
				Seen.Add(Message, &bAlreadySeen);
				if (!bAlreadySeen && !Details.Contains(Message)) // validators repeat messages across internal retries
				{
					Values.Add(MakeShared<FJsonValueObject>(ParseValidatorMessage(Message)));
				}
			}
			Event->SetArrayField(Field, Values);
		};
		AddMessages(TEXT("errors"), InValidator.GetErrorMessages());
		AddMessages(TEXT("warnings"), InValidator.GetWarningMessages());
		AddMessages(TEXT("notes"), InValidator.GetNoteMessages());

		TArray<TSharedPtr<FJsonValue>> DetailValues;
		Algo::Transform(Details, DetailValues, [](const FString& InDetail) { return MakeShared<FJsonValueString>(StripMessageTags(InDetail)); });
		Event->SetArrayField(TEXT("details"), DetailValues);

		TArray<TSharedPtr<FJsonValue>> LinkValues;
		for (const FValidatorLink& Link : InValidator.GetLinks())
		{
			TSharedRef<FJsonObject> LinkObject = MakeShared<FJsonObject>();
			LinkObject->SetStringField(TEXT("label"), Link.Label);
			LinkObject->SetStringField(TEXT("url"), Link.Url);
			LinkValues.Add(MakeShared<FJsonValueObject>(LinkObject));
		}
		Event->SetArrayField(TEXT("links"), LinkValues);

		TSet<FString> Reported(Details);
		Reported.Append(InValidator.GetErrorMessages());
		Reported.Append(InValidator.GetWarningMessages());
		Reported.Append(InValidator.GetNoteMessages());
		const FString Name = InValidator.GetValidatorName();
		Event->SetArrayField(TEXT("log"), InLog != nullptr ? MakeLogValues(InLog->TakeLines(Name, Reported)) : TArray<TSharedPtr<FJsonValue>>());
		const FString LogFile = InLog != nullptr ? InLog->GetLogFile(Name) : FString();
		if (!LogFile.IsEmpty())
		{
			Event->SetStringField(TEXT("log_file"), FPaths::ConvertRelativePathToFull(LogFile));
		}
		return Event;
	}

	TSharedRef<FJsonObject> MakeValidatorLinkEvent(const FValidatorBase& InValidator, const FValidatorLink& InLink)
	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("validator_link"));
		Event->SetStringField(TEXT("id"), InValidator.GetValidatorNameId().ToString());
		Event->SetStringField(TEXT("name"), InValidator.GetValidatorName());
		Event->SetStringField(TEXT("label"), InLink.Label);
		Event->SetStringField(TEXT("url"), InLink.Url);
		return Event;
	}

	TSharedRef<FJsonObject> MakeValidatorListEvent(const FTasksService& InTasks)
	{
		TArray<TSharedPtr<FJsonValue>> Entries;
		for (const TWeakPtr<const FValidatorBase>& WeakValidator : InTasks.GetTasks())
		{
			if (const TSharedPtr<const FValidatorBase> Validator = WeakValidator.Pin())
			{
				TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("id"), Validator->GetValidatorNameId().ToString());
				Entry->SetStringField(TEXT("name"), Validator->GetValidatorName());
				Entry->SetBoolField(TEXT("required"), Validator->Definition->IsRequired);
				Entry->SetBoolField(TEXT("enabled"), Validator->IsEnabled());
				Entry->SetBoolField(TEXT("applicable"), InTasks.IsTaskRelevantToCL(Validator->GetValidatorNameId()));
				Entry->SetArrayField(TEXT("depends_on"), MakeStringArray(Validator->Definition->DependsOn));
				Entry->SetBoolField(TEXT("needs_shelf"), Validator->Definition->bRequireShelveOperation);
				Entries.Add(MakeShared<FJsonValueObject>(Entry));
			}
		}

		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("validators"));
		Event->SetArrayField(TEXT("validators"), Entries);
		return Event;
	}
}
