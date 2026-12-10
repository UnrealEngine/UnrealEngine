// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationBatchBuilder.h"
#include "LocalizationConfigFileWriter.h"
#include "LocalizationJobHostContext.h"
#include "Templates/SharedPointer.h"

#define UE_API LOCALIZATIONPIPELINE_API

class FLocalizationSCC;

namespace UE::Localization::Pipeline
{

/** One complete localization run, from asking the vendor for translations to checking in the result. */
struct FRunRequest
{
	/** Which targets to run over, and which plugins and platforms to include. */
	FBatchRequest BatchRequest;

	/** Steps to perform. Gather is refused here - it loads assets, so it needs an editor. */
	TArray<FString> RequestedStepNames;

	/** The translation service to exchange .po files with, or empty to run without one. */
	FString VendorId;

	/** Branch suffix for file names at the vendor, so branches do not share files. */
	FString LocalizationBranchName;

	/** Extra arguments passed through to any step the host supplies as a commandlet. */
	FString AdditionalStepArguments;

	/** Copyright line for generated headers. Empty reads it from the project's DefaultGame.ini. */
	FString CopyrightNotice;

	/** Config file templates for auto-generated plugin targets. Empty uses the built-in defaults. */
	TArray<FLocalizationConfigFile> TemplateConfigFiles;

	/** Skip importing a target whose download brought nothing new, when nothing it recorded says an import is still owed.
	 * Needs a download and an export in the same run, a workspace revision and revision control; without any of them,
	 * every target imports. */
	bool bImportOnlyChangedPO = false;

	/** Revision control revision the whole workspace is synced to, which every step records in the targets' localization
	 * info files. Empty when it isn't known for sure, which makes the steps clear what they recorded instead. */
	FString WorkspaceRevision;

	/** Change nothing: no file is replaced, as every step writes _dryrun files that later ones read in their place (the
	 * downloads included), nothing is sent to the vendor and nothing is opened in revision control. The localization
	 * folders are still synced to head first, as UAT syncs them in a dry run too. */
	bool bIsRunningDryRun = false;

	/** Run every target's config files in one job, as UAT's -ConsolidateConfigFiles runs them in one commandlet, rather
	 * than one job per target. A job that fails leaves its targets out of the upload either way, and the run goes on. */
	bool bConsolidateConfigFiles = false;

	/** Run only the requested steps of a monolithic config, as UAT's -FilterMonolithicConfigSteps does. Without it UAT
	 * runs every step such a config declares, gathers included, which this run cannot, so it refuses the config. */
	bool bFilterMonolithicConfigSteps = false;

	/** Leave auto-generated config files on disk afterwards, for working out why a run did what it did. */
	bool bPreserveGeneratedConfigFiles = false;

	/** In a dry run, keep the _dryrun files already there when the run starts, rather than deleting them. The run
	 * schedules the jobs and steps, so the cleanup is entirely its own: they clean up nothing. */
	bool bDisableDryRunStartCleanup = false;

	/** In a dry run, delete the _dryrun files when the run ends, once every job has run. By default they are kept for
	 * inspection. */
	bool bEnableDryRunEndCleanup = false;

	/** Report what would run without running it. Stronger than a dry run, which still runs the steps. */
	bool bScheduleOnly = false;

	/** Open every file the run changes in revision control. Needs a provider selected - on a command line,
	 * -SCCProvider=Perforce and its connection settings. Ignored in a dry run, which opens nothing. */
	bool bEnableSourceControl = false;

	/** Check in what was opened, once the run succeeds. Requires bEnableSourceControl. */
	bool bSubmitChanges = false;

	/** Changelist description to submit under. Empty uses UAT's, which names the workspace revision. */
	FString ChangelistDescription;

	/** Adds #skipci so a translation-only changelist does not trigger incremental CI builds. */
	bool bSkipContinuousIntegration = false;

	/** Revision control to open files through, or null to let the run create its own. Supplying one makes
	 * bEnableSourceControl redundant. */
	TSharedPtr<FLocalizationSCC> SourceControlInfo;

	/** Hooks from whatever is hosting the run - progress, cancellation - or null when standalone. */
	TSharedPtr<const FJobHostContext> HostContext;
};

/** What the run did, step by step. */
struct FRunResult
{
	/** Localization targets the run planned, across every batch. */
	int32 NumTargets = 0;
	int32 NumConfigFiles = 0;

	int32 NumFilesDownloaded = 0;
	int32 NumFilesUploaded = 0;

	/** Downloaded files that only restated the ones already held. */
	int32 NumFilesUnchanged = 0;

	/** Targets whose import was skipped, as their download brought nothing new. */
	int32 NumImportsSkipped = 0;

	/** .po files whose translations changed, as opposed to being rewritten with a new timestamp. */
	int32 NumPortableObjectFilesChanged = 0;

	/** Whether the run checked its changes in, as opposed to leaving them open or having none. */
	bool bSubmitted = false;

	bool bSucceeded = false;
};

/** Runs a localization job end to end: plan, generate config, download, run steps, upload, finalize. One call so
 * the dashboard and the command line cannot drift into running different sequences. It mimics UAT's Localize command
 * for now, its shortcomings included, rather than doing better: the two are to behave alike until this one replaces it. May run off the game thread as
 * long as the game thread keeps ticking, as an editor's does, since that is where HTTP completions are delivered.
 * Revision control has to be driven from the game thread, so a run that opens or submits files must run there, or be given
 * a connection made there (SourceControlInfo) and a host context whose RunOnGameThreadCallback hands work over to it. */
UE_API FRunResult RunLocalization(const FRunRequest& Request);

/** Whether the requested steps can run without an editor. Only Gather cannot, since it loads assets. */
UE_API bool CanRunWithoutEditor(const TArray<FString>& RequestedStepNames);

/** Deletes the _dryrun files a dry run wrote under the batches' Content/Localization directories, the same place UAT
 * cleans: a target writing elsewhere keeps its own. Matched on both the suffix and the extension, so this can only
 * remove what a run produces. Returns how many were deleted, and gives in OutNumFailed, if set, how many could not be. */
UE_API int32 DeleteDryRunFiles(const TArray<FLocalizationBatch>& Batches, const FString& ProjectRoot, int32* OutNumFailed = nullptr);

}

#undef UE_API
