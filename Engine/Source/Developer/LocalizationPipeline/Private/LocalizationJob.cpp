// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationJob.h"

#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "LocalizationFileUtil.h"
#include "LocalizationSourceControlUtil.h"
#include "LocTextHelper.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedSlowTask.h"
#include "SourceControlHelpers.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

// Category and structured-log id are unchanged from when this was the GatherText commandlet, so existing
// log parsing and Horde issue matching keep working.
DEFINE_LOG_CATEGORY_STATIC(LogGatherTextCommandlet, Log, All);
namespace GatherTextCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;

	static bool bAllowParallelTasks = true;
	static FAutoConsoleVariableRef CVarAllowParallelTasks(TEXT("Localization.AllowParallelGatherTextTasks"), bAllowParallelTasks, TEXT("True to allow the GatherText commandlet to run tasks in parallel, or false to force everything to run in sequence"));
}

namespace UE::Localization::Pipeline
{

FLocalizationJob::FLocalizationJob(FJobRequest InRequest)
	: Request(MoveTemp(InRequest))
{
}

FLocalizationJob::~FLocalizationJob() = default;

bool FLocalizationJob::Run()
{
	if (!ensureMsgf(!bHasRun, TEXT("A localization job runs once: make a new one to run again.")))
	{
		return false;
	}
	bHasRun = true;

	if (Request.ConfigFilePaths.IsEmpty())
	{
		UE_LOGFMT(LogGatherTextCommandlet, Error, "No localization config files were given to run.",
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Every write the steps make goes to a _dryrun file, and every read prefers one. Set for the whole job, as steps run in
	// parallel and this is only safe to change while none of them are.
	const UE::Localization::FileUtil::FScopedDryRun DryRun(Request.bIsRunningDryRun);

	ON_SCOPE_EXIT
	{
		for (const FString& ConfigFilePath : Request.ConfigFilePaths)
		{
			if (GConfig->FindConfigFile(ConfigFilePath))
			{
				GConfig->UnloadFile(ConfigFilePath);
			}
		}
	};

	if (!ScheduleConfigs())
	{
		return false;
	}

	if (Request.bScheduleOnly)
	{
		return true;
	}

	// The job schedules the steps, so it cleans up for them, and they clean up nothing. When the job is itself one step
	// of a larger run, such as a host that runs several jobs as one dry run, that run owns the cleanup and clears both
	// flags, so the job cleans up nothing either.
	if (Request.bIsRunningDryRun && Request.bDeleteDryRunFilesAtStart)
	{
		// One left behind would be read in place of its real file, so the run would not show what a real one does
		if (!DeleteDryRunFiles())
		{
			UE_LOGF(LogGatherTextCommandlet, Error,
				"Dry run: could not delete the _dryrun files a previous run left (see the warnings above), which this run would read in place of the real files.");
			return false;
		}
	}

	// Only when the job owns the cleanup (see above): a larger run cleans up at its own end, once every job has run
	ON_SCOPE_EXIT
	{
		if (Request.bIsRunningDryRun && Request.bDeleteDryRunFilesAtEnd)
		{
			DeleteDryRunFiles();
		}
	};

	const bool bPhasesSucceeded = ExecutePhases();
	if (Request.OnAllPhasesExecuted)
	{
		Request.OnAllPhasesExecuted();
	}
	if (!bPhasesSucceeded)
	{
		return false;
	}

	// Deletes real per-platform files, which a dry run must not. Also when the requested steps left nothing to run: it only
	// removes the platform folders the configs' split settings no longer want, so it deletes exactly what a full run would.
	if (!Request.bIsRunningDryRun)
	{
		CleanupStalePlatformData();
	}

	return true;
}

bool FLocalizationJob::ScheduleConfigs()
{
	FScopedSlowTask SlowTask(Request.ConfigFilePaths.Num(), (Request.HostContext && Request.HostContext->SlowTaskMessageOverride) ? *Request.HostContext->SlowTaskMessageOverride : NSLOCTEXT("GatherTextCommandlet", "GatherTextTask.SchedulingTasks", "Scheduling Localization Tasks for Targets..."));

	for (const FString& ConfigFilePath : Request.ConfigFilePaths)
	{
		SlowTask.EnterProgressFrame();

		if (SlowTask.ShouldCancel() || (Request.HostContext && Request.HostContext->ShouldAbort()))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "GatherText aborted!",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		if (!GConfig->Find(ConfigFilePath))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Loading Config File '{configFile}' failed.",
				("configFile", ConfigFilePath),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		if (!ScheduleConfig(ConfigFilePath))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Scheduling tasks from '{configFile}' failed.",
				("configFile", ConfigFilePath),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}
	}

	// A phase with a single parallel step gains nothing from the fan-out, so fold it in with the
	// sequential ones and skip the overhead.
	for (int32 PhaseIndex = (int32)EStepPhase::FirstPhase; PhaseIndex < (int32)EStepPhase::NumPhases; ++PhaseIndex)
	{
		if (FPhase& Phase = Phases[PhaseIndex];
			Phase.ParallelSteps.Num() == 1)
		{
			UE_LOGF(LogGatherTextCommandlet, Display, "Phase '%ls' has a single parallel task. Adding it to the end of its sequential tasks.", LexToString((EStepPhase)PhaseIndex));
			Phase.SequentialSteps.Add(MoveTemp(Phase.ParallelSteps[0]));
			Phase.ParallelSteps.Reset();
		}
	}

	// Log the full set of work that we scheduled for each phase
	for (int32 PhaseIndex = (int32)EStepPhase::FirstPhase; PhaseIndex < (int32)EStepPhase::NumPhases; ++PhaseIndex)
	{
		auto BuildStepStatsReport = [](const TArray<FScheduledStep>& Steps)
		{
			TMap<FString, int32> NumStepsByName;
			for (const FScheduledStep& Scheduled : Steps)
			{
				++NumStepsByName.FindOrAdd(Scheduled.DisplayName);
			}

			FString StepStatsReport;
			bool bAddComma = false;
			for (const TTuple<FString, int32>& NumStepsForName : NumStepsByName)
			{
				if (bAddComma)
				{
					StepStatsReport += TEXT(", ");
				}
				StepStatsReport.AppendInt(NumStepsForName.Value);
				StepStatsReport += TEXT(' ');
				StepStatsReport += NumStepsForName.Key;
				bAddComma = true;
			}
			return StepStatsReport;
		};

		const FPhase& Phase = Phases[PhaseIndex];
		UE_LOGF(LogGatherTextCommandlet, Display, "Phase '%ls':\n\t%d sequential task(s): %ls\n\t%d parallel tasks(s): %ls",
			LexToString((EStepPhase)PhaseIndex),
			Phase.SequentialSteps.Num(), *BuildStepStatsReport(Phase.SequentialSteps),
			Phase.ParallelSteps.Num(), *BuildStepStatsReport(Phase.ParallelSteps));
	}

	return true;
}

bool FLocalizationJob::ScheduleConfig(const FString& ConfigFilePath)
{
	UE_LOGF(LogGatherTextCommandlet, Display, "Scheduling GatherText tasks for '%ls'", *ConfigFilePath);

	// Read the platform split mode to use
	ELocTextPlatformSplitMode PlatformSplitMode = ELocTextPlatformSplitMode::None;
	{
		const FConfigReader CommonConfig(ConfigFilePath, TEXT("CommonSettings"));

		FString PlatformSplitModeString;
		if (CommonConfig.GetString(TEXT("PlatformSplitMode"), PlatformSplitModeString))
		{
			UEnum* PlatformSplitModeEnum = FindObjectChecked<UEnum>(nullptr, TEXT("/Script/Localization.ELocTextPlatformSplitMode"));
			const int64 PlatformSplitModeInt = PlatformSplitModeEnum->GetValueByName(*PlatformSplitModeString);
			if (PlatformSplitModeInt != INDEX_NONE)
			{
				PlatformSplitMode = (ELocTextPlatformSplitMode)PlatformSplitModeInt;
			}
		}
	}

	FString LocalizationTargetName;
	{
		const FConfigReader CommonConfig(ConfigFilePath, TEXT("CommonSettings"));
		FString ManifestName;
		CommonConfig.GetString(TEXT("ManifestName"), ManifestName);
		LocalizationTargetName = FPaths::GetBaseFilename(ManifestName);
	}

	FString CopyrightNotice;
	{
		const FConfigReader CommonConfig(ConfigFilePath, TEXT("CommonSettings"));
		if (!CommonConfig.GetString(TEXT("CopyrightNotice"), CopyrightNotice))
		{
			CopyrightNotice = Request.DefaultCopyrightNotice;
		}
	}

	// Basic helper that the steps take their file notifies and split mode from
	TSharedRef<FLocTextHelper> GatherManifestHelper = MakeShared<FLocTextHelper>(
		LocalizationTargetName,
		MakeShared<FLocFileSCCNotifies>(Request.SourceControlInfo),
		PlatformSplitMode);
	GatherManifestHelper->SetCopyrightNotice(CopyrightNotice);
	GatherManifestHelper->LoadManifest(ELocTextHelperLoadFlags::Create);

	// Read the list of steps from the config file (they all have the format GatherTextStep{N})
	static const FString StepSectionPrefix = TEXT("GatherTextStep");
	TArray<FString> StepNames;
	GConfig->GetSectionNames(ConfigFilePath, StepNames);
	StepNames.RemoveAllSwap([](const FString& InStepName)
	{
		return !InStepName.StartsWith(StepSectionPrefix);
	});

	// Make sure the steps are sorted in ascending order (by numerical suffix)
	StepNames.Sort([](const FString& InStepNameOne, const FString& InStepNameTwo)
	{
		return FCString::Atoi(*InStepNameOne.RightChop(StepSectionPrefix.Len()))
			< FCString::Atoi(*InStepNameTwo.RightChop(StepSectionPrefix.Len()));
	});

	FScheduledConfig ScheduledConfig;
	ScheduledConfig.ConfigFilePath = ConfigFilePath;
	ScheduledConfig.TargetName = LocalizationTargetName;
	ScheduledConfig.PlatformSplitMode = PlatformSplitMode;

	// Every target's word count report row in a run carries the time the run was given, as with the commandlets
	TOptional<FDateTime> Timestamp;
	if (FString TimeStampValue; FParse::Value(*Request.AdditionalStepArguments, TEXT("-TimeStamp="), TimeStampValue) && !TimeStampValue.IsEmpty())
	{
		if (FDateTime ParsedTimestamp; FDateTime::Parse(*TimeStampValue, ParsedTimestamp))
		{
			Timestamp = ParsedTimestamp;
		}
	}

	// Conflicts are recorded as the gather steps run, so when a run skips a config's gather steps, its conflict report
	// would come out empty: the report step is told, and leaves it as it is
	bool bHasGatheredText = true;
	if (!Request.RequestedStepNames.IsEmpty() && !Request.RequestedStepNames.Contains(TEXT("Gather")))
	{
		for (const FString& StepName : StepNames)
		{
			FString CommandletClassName;
			GConfig->GetString(*StepName, TEXT("CommandletClass"), CommandletClassName, ConfigFilePath);
			if (const TCHAR* KnownStep = GetLocalizationStepForCommandletClass(CommandletClassName + TEXT("Commandlet"));
				KnownStep && FCString::Strcmp(KnownStep, TEXT("Gather")) == 0)
			{
				bHasGatheredText = false;
				break;
			}
		}
	}

	// A gather writes the reports too, so asking for it asks for them, as a split target's _Gather config ends with them
	auto IsStepRequested = [this](const TCHAR* InStepName)
	{
		return Request.RequestedStepNames.Contains(InStepName)
			|| (FCString::Strcmp(InStepName, TEXT("GenerateReports")) == 0 && Request.RequestedStepNames.Contains(TEXT("Gather")));
	};

	EStepPhase PreviousStepPhase = EStepPhase::FirstPhase;
	bool bPreviousStepWasParallel = false;
	for (const FString& StepName : StepNames)
	{
		const FConfigReader StepConfig(ConfigFilePath, StepName);

		FString CommandletClassName;
		GConfig->GetString(*StepName, TEXT("CommandletClass"), CommandletClassName, ConfigFilePath);
		CommandletClassName += TEXT("Commandlet");

		// A step declares its own phase, but not until it exists - and a gather step cannot be created without an
		// editor. A monolithic config declares its gather alongside the rest, so an import-only run would fail on it.
		if (!Request.RequestedStepNames.IsEmpty())
		{
			if (const TCHAR* KnownStep = GetLocalizationStepForCommandletClass(CommandletClassName);
				KnownStep && !IsStepRequested(KnownStep))
			{
				UE_LOGF(LogGatherTextCommandlet, Display, "Skipping %ls: %ls. Its '%ls' step was not requested.", *StepName, *CommandletClassName, KnownStep);
				continue;
			}
		}

		TUniquePtr<IStep> Step = FStepRegistry::Create(*CommandletClassName);
		if (!Step)
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "The commandlet name {commandletName} in section {section} is invalid.",
				("commandletName", CommandletClassName),
				("section", StepName),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			continue;
		}

		TUniquePtr<FStepContext> Context = MakeUnique<FStepContext>(StepConfig, GatherManifestHelper);
		Context->SourceControlInfo = Request.SourceControlInfo;
		Context->HostContext = Request.HostContext;
		Context->bIsRunningDryRun = Request.bIsRunningDryRun;
		Context->WorkspaceRevision = Request.WorkspaceRevision;
		Context->Timestamp = Timestamp;
		Context->bHasGatheredText = bHasGatheredText;
		// The separator is added here rather than assumed of the caller: without it the section name runs
		// into the next argument, and -Section=GatherTextStep0-SomethingElse=1 parses as a section called
		// that, which no config file has.
		FString AdditionalArguments = Request.AdditionalStepArguments.TrimStartAndEnd();
		if (!AdditionalArguments.IsEmpty())
		{
			AdditionalArguments.InsertAt(0, TEXT(' '));
		}

		Context->CommandletParams = FString::Printf(TEXT("-Config=\"%ls\" -Section=%ls%ls"),
			*ConfigFilePath, *StepName, *AdditionalArguments);

		if (Request.OnStepScheduling)
		{
			Request.OnStepScheduling(*Step, *Context);
		}

		// In a dry run, a step that has not said it can run as one is skipped
		if (Request.bIsRunningDryRun && !Step->ShouldRunInDryRun())
		{
			UE_LOGF(LogGatherTextCommandlet, Display, "Should not run %ls: %ls in a dry run. Skipping.", *StepName, *CommandletClassName);
			SkippedSteps.Add(MoveTemp(Step));
			continue;
		}

		// Where this step writes a report of its own, a dry run writes its _dryrun version too
		if (FString StepDestinationPath; Request.bIsRunningDryRun && StepConfig.GetPath(TEXT("DestinationPath"), StepDestinationPath))
		{
			DryRunStepDirectories.Add(MoveTemp(StepDestinationPath));
		}

		const bool bParallelStep = Step->CanParallelize();
		EStepPhase StepPhase = PreviousStepPhase;
		{
			if (!Step->ConfigurePhase(*Context))
			{
				UE_LOGFMT(LogGatherTextCommandlet, Error, "The commandlet name {commandletName} in section {section} failed to configure a valid phase.",
					("commandletName", CommandletClassName),
					("section", StepName),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
				return false;
			}

			StepPhase = Step->GetPhase();
			if (StepPhase == EStepPhase::NumPhases)
			{
				StepPhase = EStepPhase::Undefined;
				UE_LOGFMT(LogGatherTextCommandlet, Error, "The commandlet name {commandletName} in section {section} returned an invalid phase. It will be set to Undefined.",
					("commandletName", CommandletClassName),
					("section", StepName),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
			}
			if (StepPhase == EStepPhase::Undefined)
			{
				StepPhase = PreviousStepPhase;
				if (bPreviousStepWasParallel && !bParallelStep)
				{
					// Sequential steps run before parallel ones within a phase, so a sequential step following
					// a parallel one has to move to the next phase to still run after it.
					if (int32 PhaseIndex = (int32)StepPhase;
						PhaseIndex < (int32)EStepPhase::NumPhases - 1)
					{
						StepPhase = (EStepPhase)(PhaseIndex + 1);
					}
				}
				UE_LOGFMT(LogGatherTextCommandlet, Warning, "The commandlet name {commandletName} in section {section} is using an Undefined phase and has been placed in the {phase} phase. You should upgrade your commandlet to use a specific phase to ensure it gets sequenced correctly!",
					("commandletName", CommandletClassName),
					("section", StepName),
					("phase", LexToString(StepPhase)),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
			}

			bPreviousStepWasParallel = bParallelStep;
			PreviousStepPhase = StepPhase;
		}

		// Filtered after the sequencing above has seen this step, so the Undefined-phase fallback chain
		// stays intact for whatever follows it. A section that both imports and exports takes the Import phase: configs keep
		// the two in separate sections, which this relies on.
		if (!Request.RequestedStepNames.IsEmpty())
		{
			if (const TCHAR* RequiredStep = GetLocalizationStepForPhase(StepPhase);
				RequiredStep && !Request.RequestedStepNames.Contains(RequiredStep))
			{
				UE_LOGF(LogGatherTextCommandlet, Display, "Skipping %ls: %ls. Its '%ls' step was not requested.", *StepName, *CommandletClassName, RequiredStep);
				SkippedSteps.Add(MoveTemp(Step));
				continue;
			}
		}

		check(StepPhase < EStepPhase::NumPhases);

		FScheduledStepInfo& StepInfo = ScheduledConfig.Steps.AddDefaulted_GetRef();
		StepInfo.Step = Step.Get();
		StepInfo.Phase = StepPhase;
		StepInfo.SectionName = StepName;
		StepInfo.DisplayName = CommandletClassName;

		FPhase& Phase = Phases[(int32)StepPhase];
		FScheduledStep& Scheduled = (bParallelStep ? Phase.ParallelSteps : Phase.SequentialSteps).AddDefaulted_GetRef();
		Scheduled.DisplayName = Step->GetDisplayName();
		if (Scheduled.DisplayName.IsEmpty())
		{
			Scheduled.DisplayName = CommandletClassName;
		}
		Scheduled.Step = MoveTemp(Step);
		Scheduled.Context = MoveTemp(Context);
	}

	if (Request.OnConfigScheduled && !Request.OnConfigScheduled(ScheduledConfig))
	{
		return false;
	}

	// Where a dry run of this config writes its _dryrun files
	if (Request.bIsRunningDryRun)
	{
		const FConfigReader CommonConfig(ConfigFilePath, TEXT("CommonSettings"));
		for (const TCHAR* PathKey : { TEXT("SourcePath"), TEXT("DestinationPath") })
		{
			if (FString TargetPath; CommonConfig.GetPath(PathKey, TargetPath))
			{
				DryRunTargetDirectories.Add(MoveTemp(TargetPath));
			}
		}
	}

	// Note the per-platform output root this config owns, so CleanupStalePlatformData can tell which of
	// the platform folders on disk this run still wants.
	{
		const FConfigReader CommonConfig(ConfigFilePath, TEXT("CommonSettings"));

		FString DestinationPath;
		if (CommonConfig.GetPath(TEXT("DestinationPath"), DestinationPath))
		{
			FString PlatformLocalizationPath = DestinationPath / FPaths::GetPlatformLocalizationFolderName();
			FSplitPlatformConfig& SplitPlatformConfig = SplitPlatformConfigs.FindOrAdd(MoveTemp(PlatformLocalizationPath));

			if (GatherManifestHelper->ShouldSplitPlatformData())
			{
				SplitPlatformConfig.bShouldSplitPlatformData = true;
				SplitPlatformConfig.PlatformsToSplit.Append(GatherManifestHelper->GetPlatformsToSplit());
			}
		}
		else
		{
			UE_LOGFMT(LogGatherTextCommandlet, Warning, "No destination path specified in the 'CommonSettings' section. Cannot check for stale per-platform data!",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
	}

	return true;
}

void FLocalizationJob::CleanupStalePlatformData()
{
	IFileManager& FileManager = IFileManager::Get();

	// Revision control only for a run that uses it: a provider the host happens to have connected is not this run's to use,
	// as a commandlet without -EnableSCC never initializes one. It is asked on the game thread, through the host when the job
	// is elsewhere; with no way to reach it, the file is deleted locally only.
	const bool bCanReachGameThread = IsInGameThread() || (Request.HostContext.IsValid() && Request.HostContext->RunOnGameThreadCallback);
	const bool bCanUseSourceControl = Request.SourceControlInfo.IsValid() && bCanReachGameThread;
	auto RemoveDirectory = [this, &FileManager, bCanUseSourceControl](const TCHAR* InDirectory)
	{
		FileManager.IterateDirectoryRecursively(InDirectory,
			[this, &FileManager, bCanUseSourceControl](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
		{
			if (!bIsDirectory)
			{
				bool bMarkedForDelete = false;
				if (bCanUseSourceControl)
				{
					auto MarkForDelete = [FilenameOrDirectory, &bMarkedForDelete]()
					{
						bMarkedForDelete = USourceControlHelpers::IsAvailable() && USourceControlHelpers::MarkFileForDelete(FilenameOrDirectory);
					};
					if (Request.HostContext.IsValid())
					{
						Request.HostContext->RunOnGameThread(MarkForDelete);
					}
					else
					{
						MarkForDelete();
					}
				}
				if (!bMarkedForDelete)
				{
					FileManager.Delete(FilenameOrDirectory, false, true);
				}
			}
			return true;
		});
		FileManager.DeleteDirectory(InDirectory, false, true);
	};

	for (const TTuple<FString, FSplitPlatformConfig>& SplitPlatformConfig : SplitPlatformConfigs)
	{
		if (!FileManager.DirectoryExists(*SplitPlatformConfig.Key))
		{
			continue;
		}

		if (SplitPlatformConfig.Value.bShouldSplitPlatformData)
		{
			// Remove any stale platform sub-folders
			FileManager.IterateDirectory(*SplitPlatformConfig.Key, [&SplitPlatformConfig, &RemoveDirectory](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
			{
				if (bIsDirectory)
				{
					const FString SplitPlatformName = FPaths::GetCleanFilename(FilenameOrDirectory);
					if (!SplitPlatformConfig.Value.PlatformsToSplit.Contains(SplitPlatformName))
					{
						RemoveDirectory(FilenameOrDirectory);
					}
				}
				return true;
			});
		}
		else
		{
			// Remove the entire Platforms folder
			RemoveDirectory(*SplitPlatformConfig.Key);
		}
	}
}

bool FLocalizationJob::DeleteDryRunFiles() const
{
	int32 NumDeleted = 0;
	int32 NumFailed = 0;
	for (const FString& Directory : DryRunTargetDirectories)
	{
		int32 NumFailedInDirectory = 0;
		NumDeleted += UE::Localization::FileUtil::DeleteDryRunFiles(Directory, /*bRecursive*/true, &NumFailedInDirectory);
		NumFailed += NumFailedInDirectory;
	}
	for (const FString& Directory : DryRunStepDirectories)
	{
		int32 NumFailedInDirectory = 0;
		NumDeleted += UE::Localization::FileUtil::DeleteDryRunFiles(Directory, /*bRecursive*/false, &NumFailedInDirectory);
		NumFailed += NumFailedInDirectory;
	}

	UE_LOGF(LogGatherTextCommandlet, Display, "Dry run: deleted %d _dryrun file(s), could not delete %d.", NumDeleted, NumFailed);
	return NumFailed == 0;
}

bool FLocalizationJob::ExecutePhases()
{
	auto RunStep = [](const FScheduledStep& Scheduled)
	{
		const double StepStartTime = FPlatformTime::Seconds();
		UE_LOGF(LogGatherTextCommandlet, Display, "Executing %ls (params: %ls)", *Scheduled.DisplayName, *Scheduled.Context->CommandletParams);

		if (!Scheduled.Step->Run(*Scheduled.Context))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "{commandletName} reported an error (params: {params}).",
				("commandletName", Scheduled.DisplayName),
				("params", Scheduled.Context->CommandletParams),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		UE_LOGF(LogGatherTextCommandlet, Display, "Executing %ls took %.2f seconds (params: %ls)", *Scheduled.DisplayName, FPlatformTime::Seconds() - StepStartTime, *Scheduled.Context->CommandletParams);
		return true;
	};

	FScopedSlowTask SlowTask((int32)EStepPhase::NumPhases, (Request.HostContext && Request.HostContext->SlowTaskMessageOverride) ? *Request.HostContext->SlowTaskMessageOverride : NSLOCTEXT("GatherTextCommandlet", "GatherTextTask.RunningTasks", "Running Localization Tasks for Targets..."));

	auto ShouldAbort = [this, &SlowTask]()
	{
		if (SlowTask.ShouldCancel() || (Request.HostContext && Request.HostContext->ShouldAbort()))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "GatherText aborted!",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return true;
		}
		return false;
	};

	const bool bCanRunParallelSteps = GatherTextCommandlet::bAllowParallelTasks && (!Request.HostContext || Request.HostContext->IsThreadSafe());
	UE_LOGF(LogGatherTextCommandlet, Display, "CanRunParallelTasks: %ls", bCanRunParallelSteps ? TEXT("Yes") : TEXT("No"));

	for (int32 PhaseIndex = (int32)EStepPhase::FirstPhase; PhaseIndex < (int32)EStepPhase::NumPhases; ++PhaseIndex)
	{
		SlowTask.EnterProgressFrame();

		if (ShouldAbort())
		{
			return false;
		}

		const FPhase& Phase = Phases[PhaseIndex];
		if (Phase.SequentialSteps.IsEmpty() && Phase.ParallelSteps.IsEmpty())
		{
			continue;
		}

		const double PhaseStartTime = FPlatformTime::Seconds();
		UE_LOGF(LogGatherTextCommandlet, Display, "Running phase '%ls' (%d sequential tasks and %d parallel tasks).", LexToString((EStepPhase)PhaseIndex), Phase.SequentialSteps.Num(), Phase.ParallelSteps.Num());

		if (Phase.SequentialSteps.Num() > 0)
		{
			const double SequentialStartTime = FPlatformTime::Seconds();
			UE_LOGF(LogGatherTextCommandlet, Display, "Running %d sequentials task(s) in phase '%ls'...", Phase.SequentialSteps.Num(), LexToString((EStepPhase)PhaseIndex));

			int32 StepProgress = 0;
			for (const FScheduledStep& Scheduled : Phase.SequentialSteps)
			{
				UE_LOGF(LogGatherTextCommandlet, Display, "Starting sequential task %d of %d in phase '%ls'...", ++StepProgress, Phase.SequentialSteps.Num(), LexToString((EStepPhase)PhaseIndex));

				if (ShouldAbort())
				{
					return false;
				}

				if (Request.HostContext)
				{
					Request.HostContext->RunTick();
				}

				if (!RunStep(Scheduled))
				{
					return false;
				}
			}

			UE_LOGF(LogGatherTextCommandlet, Display, "%d sequentials task(s) in phase '%ls' took %.2f seconds.", Phase.SequentialSteps.Num(), LexToString((EStepPhase)PhaseIndex), FPlatformTime::Seconds() - SequentialStartTime);
		}

		if (ShouldAbort())
		{
			return false;
		}

		if (Phase.ParallelSteps.Num() > 0)
		{
			const double ParallelStartTime = FPlatformTime::Seconds();
			UE_LOGF(LogGatherTextCommandlet, Display, "Starting %d parallel task(s) in phase '%ls'...", Phase.ParallelSteps.Num(), LexToString((EStepPhase)PhaseIndex));

			if (Request.SourceControlInfo)
			{
				Request.SourceControlInfo->BeginParallelTasks();
			}

			std::atomic<bool> bFailedParallelSteps = false;
			ParallelFor(TEXT("GatherTextCommandlet"), Phase.ParallelSteps.Num(), 1,
				[this, &Phase, &RunStep, &bFailedParallelSteps](int32 StepIndex)
			{
				if (Request.HostContext)
				{
					Request.HostContext->RunTick();
				}

				if (!RunStep(Phase.ParallelSteps[StepIndex]))
				{
					bFailedParallelSteps = true;
				}
			},
			bCanRunParallelSteps ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);

			if (Request.SourceControlInfo)
			{
				FText SCCErrorStr;
				if (!Request.SourceControlInfo->EndParallelTasks(SCCErrorStr))
				{
					UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision Control error: {error}",
						("error", SCCErrorStr.ToString()),
						("id", GatherTextCommandlet::LocalizationLogIdentifier)
					);
				}
			}

			if (bFailedParallelSteps)
			{
				return false;
			}

			UE_LOGF(LogGatherTextCommandlet, Display, "%d parallel task(s) in phase '%ls' took %.2f seconds.", Phase.ParallelSteps.Num(), LexToString((EStepPhase)PhaseIndex), FPlatformTime::Seconds() - ParallelStartTime);
		}

		if (ShouldAbort())
		{
			return false;
		}

		UE_LOGF(LogGatherTextCommandlet, Display, "Phase '%ls' took %.2f seconds (%d sequential tasks and %d parallel tasks).", LexToString((EStepPhase)PhaseIndex), FPlatformTime::Seconds() - PhaseStartTime, Phase.SequentialSteps.Num(), Phase.ParallelSteps.Num());

		if (Request.OnPhaseExecuted)
		{
			Request.OnPhaseExecuted((EStepPhase)PhaseIndex);
		}
	}

	return true;
}

}
