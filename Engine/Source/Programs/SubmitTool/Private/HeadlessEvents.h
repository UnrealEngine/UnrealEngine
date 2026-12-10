// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Algo/Transform.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Logging/ValidatorLogCapture.h"
#include "Logic/Services/Interfaces/IDialogService.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Models/ModelInterface.h"
#include "Models/PreflightData.h"

// -validate's event schema for -events-file=<path>; FHeadlessEventStream documents the stream
// mechanics. The stream opens with "session_start" and ends with "result".
//
// Schema (schema_version 1). Envelope on every event: {event, seq, utc(ISO-8601 Z)}.
//   session_start      + {schema_version, tool, mode, provider, provider_reason, cl, state, create_review?, create_review_source?,
//                         official_branch?, official_stream?, official_depot_root?,
//                         official_depot_root_source?, official_branch_source?, official_chain?}
//   session_state      + {from, to}                    app-state transition
//   validators         + {validators[]}                 only with -list-validators, instead of validation
//   validation_start   + {}
//   validator_link     + {id, name, label, url}         a page the validator published while it runs, e.g. Bughawk's review
//   validator_finished + {id, name, state, required, duration_s, failure_reason?, errors[], warnings[], notes[], details[], links[],
//                         log[], log_file?}
//   input_request      + {id, kind, prompt, options[], blocks?, url?}  only with -request-input
//   preflight_status   + {id, url, template, state, outcome?, steps_done, steps_total, running[], failed[]}
//   submit_start       + {}                            only with -auto-submit
//   submit_finished    + {outcome, errors[]}           only with -auto-submit, once the submit attempt ends
//   result             + {schema_version, cl, provider, stream, verdict, exit_code, submittable,
//                         summary, required_failed, optional_failed, skipped,
//                         submitted_cl?, committed_revision?, pushed_revision?, earlier_revisions_pushed?,
//                         remote_head_before_push?, failure_reason?, last_validated_revision?, submit_warnings[]?, selected[]?,
//                         unknown_validators[]?, unknown_skipped_as_failed[]?, validators[], files[],
//                         files_truncated?, files_total?, review?, attributes?,
//                         official_branch?, official_stream?, official_depot_root?,
//                         official_depot_root_source?, official_branch_source?, official_chain?,
//                         shelving_allowed, jira_logged_in?, swarm_review_url?, swarm_review_error?}
//
// `state` on validator_finished and result.validators[] is the validator status; session_start's
// `state` and session_state's `from`/`to` are app states, drawn from a different set of values.
// `required` mirrors the validator's IsRequired flag, which is narrower than what gates submission:
// an optional validator marked bRequireCompleteWhenOptional also blocks it. Read `submittable`
// (result) for that. `verdict`
// is one of GREEN | GREEN_WITH_WARNINGS | VALIDATION_FAILED | SESSION_ERRORED | TIMEOUT |
// SUBMITTED | SUBMITTED_REVIEW_FAILED | SUBMIT_FAILED | SUBMIT_TIMEOUT | NOT_SUBMITTED | COMMITTED |
// REVIEW_UPDATED | NEEDS_INPUT | LISTED | DRY_RUN. `exit_code` is 0-6, 8 (SUBMITTED_REVIEW_FAILED: Lore only, with change
// request creation on: committed and pushed but the change request was not created; `review` carries the
// error and create_url), 9 (NEEDS_INPUT) or 10 (DRY_RUN); more
// than one verdict can map to the same code, so read `verdict` when the distinction matters.
// COMMITTED (Lore, -commit-only, exit 0): committed locally as `committed_revision`, not pushed. On Lore
// SUBMITTED needs a push: then `submitted_cl` == `pushed_revision`.
// REVIEW_UPDATED (Lore, [SubmitTool.Lore] bReviewOnlyWithoutChanges, exit 0): nothing to commit or push, so the
// change request of the pushed branch head was created or updated from the description, after validating the
// revisions since the branch's last-validated-revision metadata (none when the head is that revision). Its
// failure is SUBMIT_FAILED with `failure_reason` review_failed. `last_validated_revision?` is the revision the
// submit recorded in that metadata.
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
// precommit_check_failed | commit_failed | push_failed | review_failed | aborted | submit_timeout.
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
// result.validators[] lists {id, name, state, required} for every validator of the run (a selection's
// only), not-applicable and disabled ones included; `skipped` counts those two. The actionable findings live
// on each validator's validator_finished event, which every validator that ran or was skipped emits (a skip on a
// description addendum or the editor flag once validation ends): errors[] fail it, warnings[] warn, and notes[] (such as a
// Bughawk suggestion) do neither. Each finding in errors[]/warnings[]/notes[] is
// {file, line, severity, category?, text} - decomposed from the validator's canonical
// "<path>(<line>): <severity>: [<category>: ]<text>" message so consumers never regex the log;
// a message that doesn't match falls back to {text}. `category` is heuristic: a message whose text
// begins with a "word: " token can report that token as the category. `failure_reason` (validator_finished,
// failed validators only) is none | invalid_setup | out_of_memory | skipped_oom | cancelled | invalid_exit_code |
// errors | unspecified | no_result; no_result means the validator could not produce a result. `summary` (result) is a
// one-line recap.
// `log[]` (validator_finished) is the validator's own log since its previous report, whatever path it logged through:
// {level, text} for every LogValidatorsResult line and every LogValidators warning or error that leads with the
// validator's "[<name>]" tag and is not already one of the event's errors, warnings, notes or details. `log_file` is
// the validator's full LogValidators and LogValidatorsResult log, written to validator-logs/<name>.log beside the
// events file.
// An input_request is a question the run could not ask: `kind` is confirm (two options), choice (more) or action
// (something the operator does outside SubmitTool before a re-run), `id` is the dialog title or, for an action, the
// waiting validator's id, and `blocks` names that validator; `url`, when present, is the page where the operator does an
// action (Horde's start page for a preflight). NEEDS_INPUT (exit 9) replaces VALIDATION_FAILED when the
// run raised one and every validator that gates a preflight passed. A later run answers a confirm or choice through
// -answers-file, keyed by the request's id; an action is answered by doing it.
// `shelving_allowed` (result) is the saved consent to shelve without asking, which -always-shelve sets; without it a
// -request-input run asks "Shelve changes" before it creates or refreshes the shelf. `jira_logged_in` is present when
// Jira login is configured, and false when a Jira check would ask the user to log in. `swarm_review_url` is present when
// the CL has a Swarm review, including one -request-review created; otherwise, with -request-review,
// `swarm_review_error` says why no review was created.
// preflight_status reports the preflight the #preflight tag names (or, while the tag is empty, the newest one Horde links
// to the CL) each time Horde's answer about it changes: `state` is running or completed, `outcome` (completed only) is
// success, warnings, failure or unspecified, and `running`/`failed` name steps. Time a validator spends waiting on a
// preflight, to be started (-wait-for-preflight) or to finish, does not count toward the run's time limit.
// submit_finished reports how the submit attempt ended: `outcome` is submitted, failed or dry_run, and `errors` holds
// p4's messages for a failed one. With -dry-run the run stops at the p4 submit and ends with verdict DRY_RUN (exit 10);
// a shelf whose files differ from the CL's open files refuses the dry run before anything is deleted (NOT_SUBMITTED,
// the reason in submit_finished.errors[]), and a deleted shelf that is not restored ends it SUBMIT_FAILED (exit 5).
// -list-validators writes one validators event, {id, name, required, enabled, applicable, depends_on[], needs_shelf}
// per validator, runs nothing and ends with verdict LISTED (exit 0). -validators=<ids> runs those validators and the
// ones they depend on: `selected` echoes the ids, result.validators[] lists only those validators, the verdict
// covers only them and `submittable` is false. An unknown id ends the run with SESSION_ERRORED and lists it under
// `unknown_validators`. A -skipped-as-failed entry must match a loaded validator's id or name, or a disabled validator's
// id; one that matches none does the same under `unknown_skipped_as_failed`. -list-validators runs do not check it.

class FTasksService;

/// The JSON builders and names for the headless -validate events.
namespace HeadlessEvents
{
	/// validator_finished's log[]: {level, text} per line, the text without its leading tags.
	TArray<TSharedPtr<FJsonValue>> MakeLogValues(const TArray<FValidatorLogCapture::FLine>& InLines);
	FString StripMessageTags(const FString& InMessage);
	TSharedRef<FJsonObject> ParseValidatorMessage(const FString& InMessage);
	const TCHAR* LexValidationState(EValidationStates InState);
	const TCHAR* LexFailureReason(EFailureReason InReason);
	const TCHAR* LexAppState(ESubmitToolAppState InState);
	const TCHAR* LexInputRequestKind(EInputRequestKind InKind);
	TSharedRef<FJsonObject> MakeInputRequestEvent(const FInputRequest& InRequest);
	const TCHAR* LexSubmitOutcome(ESubmitOutcome InOutcome);
	TSharedRef<FJsonObject> MakePreflightStatusFields(const FPreflightData& InPreflight, const FString& InHordeAddress);
	TSharedRef<FJsonObject> MakeValidatorEvent(const FValidatorBase& InValidator, FValidatorLogCapture* InLog = nullptr);
	TSharedRef<FJsonObject> MakeValidatorLinkEvent(const FValidatorBase& InValidator, const FValidatorLink& InLink);
	TSharedRef<FJsonObject> MakeValidatorListEvent(const FTasksService& InTasks);

	template <typename T>
	TArray<TSharedPtr<FJsonValue>> MakeStringArray(const TArray<T>& InValues)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		Algo::Transform(InValues, Values, [](const T& InValue) { return MakeShared<FJsonValueString>(WriteToString<256>(InValue).ToString()); });
		return Values;
	}
}
