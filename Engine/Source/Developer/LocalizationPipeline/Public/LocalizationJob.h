// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationJobHostContext.h"
#include "LocalizationStepPhase.h"
#include "LocalizationStepRegistry.h"
#include "LocTextHelper.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#define UE_API LOCALIZATIONPIPELINE_API

class FLocalizationSCC;

namespace UE::Localization::Pipeline
{

/** One step of a config file, as the job scheduled it. */
struct FScheduledStepInfo
{
	/** The step, which the job owns and runs later. */
	IStep* Step = nullptr;

	/** The phase it runs in. */
	EStepPhase Phase = EStepPhase::Undefined;

	/** Its section in the config file, eg, GatherTextStep0. */
	FString SectionName;

	/** Its CommandletClass, as the job logs it. */
	FString DisplayName;
};

/** A config file whose steps the job has just scheduled. */
struct FScheduledConfig
{
	FString ConfigFilePath;

	/** The localization target the config file is for, named as its manifest is. */
	FString TargetName;

	ELocTextPlatformSplitMode PlatformSplitMode = ELocTextPlatformSplitMode::None;

	/** Its steps in config order, bar those skipped. */
	TArray<FScheduledStepInfo> Steps;
};

/** What a job was asked to do. */
struct FJobRequest
{
	/** Localization config files to run, in the order they were given. */
	TArray<FString> ConfigFilePaths;

	/** Steps the caller asked for, by name. Empty means run everything each config declares - a monolithic config
	 * declares every step it could ever run, so without this an import-only run would also perform its gather. */
	TArray<FString> RequestedStepNames;

	/** Extra arguments to pass through to steps the host supplies as commandlets. Those take everything from their
	 * command line, so anything they need, such as -WorkspaceRevision, has to be in here: the fields below are only
	 * given to the job's own steps. */
	FString AdditionalStepArguments;

	/** Copyright notice to use for targets whose config does not specify one. */
	FString DefaultCopyrightNotice;

	/** Revision control revision the whole workspace is synced to, which the job's own steps record as theirs (steps
	 * supplied as commandlets take it from -WorkspaceRevision in AdditionalStepArguments). Empty when it isn't known
	 * for sure, which makes them clear what they recorded instead. */
	FString WorkspaceRevision;

	/** Run as a dry run: steps that cannot run as one are skipped, and the rest write _dryrun files that later steps
	 * read in place of the real ones (see UE::Localization::FileUtil::FScopedDryRun). */
	bool bIsRunningDryRun = false;

	/** In a dry run, delete the _dryrun files of the config files being run before running them, so the run reads
	 * nothing a previous one left behind. The cleanup belongs entirely to whoever schedules the steps: the job, when it
	 * is the outermost run, or a host that runs several jobs or steps as one dry run, which clears these and cleans up
	 * once itself. */
	bool bDeleteDryRunFilesAtStart = true;

	/** In a dry run, delete the _dryrun files once the job is done. By default they are kept for inspection. A host that
	 * runs several jobs or steps as one dry run clears this and cleans up once at its own end, as a job cleaning up as it
	 * ends would delete what a later one reads. */
	bool bDeleteDryRunFilesAtEnd = false;

	/** Schedule the steps and report what would run, without running any of it. */
	bool bScheduleOnly = false;

	/** Revision control to check files out through, or null to run without it. */
	TSharedPtr<FLocalizationSCC> SourceControlInfo;

	/** Hooks from whatever is hosting the job, or null when it is running standalone. */
	TSharedPtr<const FJobHostContext> HostContext;

	/** Called as each step is being scheduled, once it exists and before the job asks it anything, so a host can prepare
	 * a step it supplied (the editor initializes its commandlets here, as the GatherText commandlet always has). */
	TFunction<void(IStep&, const FStepContext&)> OnStepScheduling;

	/** Called once a config file's steps are scheduled, before any of them runs, so a host can prepare the steps it
	 * supplied for the target they share (the editor decides there whether to gather the target incrementally).
	 * Returns false to fail the job. */
	TFunction<bool(const FScheduledConfig&)> OnConfigScheduled;

	/** Called once each phase that had steps has finished. Lets a host release what the phase was the last user of -
	 * the editor shuts its asset gather workers down here. */
	TFunction<void(EStepPhase)> OnPhaseExecuted;

	/** Called once all the phases have run, whether or not they succeeded, before the stale per-platform data is
	 * cleaned up. */
	TFunction<void()> OnAllPhasesExecuted;
};

/** Runs the steps declared by a set of localization config files, ordered into phases. Lives here rather than in
 * the editor so a host with no editor can run every step but gathering. Steps it cannot supply itself come from
 * FStepRegistry::SetHostResolver. A job runs once: make a new one to run again. */
class FLocalizationJob
{
public:
	UE_API explicit FLocalizationJob(FJobRequest InRequest);
	UE_API ~FLocalizationJob();

	/** Runs the job. Returns false if any step failed. A step that nothing can supply is logged as an error and skipped,
	 * as the GatherText commandlet always has; a host that must not skip any checks FStepRegistry::CanCreate first. */
	UE_API bool Run();

private:
	/** One scheduled step, with the context it will be run with. */
	struct FScheduledStep
	{
		TUniquePtr<IStep> Step;
		TUniquePtr<FStepContext> Context;
		FString DisplayName;
	};

	struct FPhase
	{
		TArray<FScheduledStep> SequentialSteps;
		TArray<FScheduledStep> ParallelSteps;
	};

	/** Per-platform output roots seen while scheduling, so stale ones can be cleaned up afterwards. */
	struct FSplitPlatformConfig
	{
		TSet<FString> PlatformsToSplit;
		bool bShouldSplitPlatformData = false;
	};

	bool ScheduleConfigs();
	bool ScheduleConfig(const FString& ConfigFilePath);
	bool ExecutePhases();

	/** Deletes per-platform output the configs no longer ask for; otherwise dropping a platform from the split list
	 * leaves its old output to be picked up as if it were current. */
	void CleanupStalePlatformData();

	/** Deletes the _dryrun files of every config file being run. @return False if any could not be deleted. */
	bool DeleteDryRunFiles() const;

	FJobRequest Request;
	FPhase Phases[(int32)EStepPhase::NumPhases];

	/** The steps the job skipped (in a dry run, or not requested), kept until it ends so that no step created later can
	 * take one's address. */
	TArray<TUniquePtr<IStep>> SkippedSteps;

	bool bHasRun = false;
	TMap<FString, FSplitPlatformConfig> SplitPlatformConfigs;

	/** Where the config files keep their files, and the directories their steps write reports to, which a dry run
	 * writes _dryrun files into. The first are searched recursively, the second are not, as they can be shared. */
	TSet<FString> DryRunTargetDirectories;
	TSet<FString> DryRunStepDirectories;
};

}

#undef UE_API
