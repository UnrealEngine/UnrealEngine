// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commandlets/GatherTextCommandlet.h"

#include "Async/ParallelFor.h"
#include "Commandlets/GatherTextFromAssetsCommandlet.h"
#include "Commandlets/GatherTextFromSourceCommandlet.h"
#include "GatherTextLocRecord.h"
#include "GeneralProjectSettings.h"
#include "HAL/FileManager.h"
#include "LocalizationFileUtil.h"
#include "LocInfoFile.h"
#include "Logging/StructuredLog.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "SourceControlHelpers.h"
#include "UObject/Class.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GatherTextCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogGatherTextCommandlet, Log, All);
namespace GatherTextCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;

	static bool bAllowParallelTasks = true;
	static FAutoConsoleVariableRef CVarAllowParallelTasks(TEXT("Localization.AllowParallelGatherTextTasks"), bAllowParallelTasks, TEXT("True to allow the GatherText commandlet to run tasks in parallel, or false to force everything to run in sequence"));
}

/**
 *	UGatherTextCommandlet
 */
UGatherTextCommandlet::UGatherTextCommandlet(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

const FString UGatherTextCommandlet::UsageText
	(
	TEXT("GatherTextCommandlet usage...\r\n")
	TEXT("    <GameName> GatherTextCommandlet -Config=<path to config ini file> [-DryRun -DisableDryRunStartCleanup -EnableDryRunEndCleanup -EnableSCC -DisableSCCSubmit -GatherType=<All | Source | Asset | Metadata> -WorkspaceRevision=<revision> -IncrementalGather]\r\n")
	TEXT("    \r\n")
	TEXT("    <path to config ini file> Full path to the .ini config file that defines what gather steps the commandlet will run.\r\n")
	TEXT("    DryRun\t Runs every step without changing any real file: what a step writes goes to a _dryrun file beside the real one, which later steps read in its place, falling back to the real file when there is none. Steps that cannot run that way are skipped. Implies -DisableSCCSubmit, and revision control is not used. -Preview is a deprecated name for it.\r\n")
	TEXT("    DisableDryRunStartCleanup\t Keeps the _dryrun files already there when a dry run starts, rather than deleting them, for a caller that runs several dry run steps in a row.\r\n")
	TEXT("    EnableDryRunEndCleanup\t Deletes the _dryrun files when a dry run ends. By default they are left for inspection.\r\n")
	TEXT("    EnableSCC\t Enables revision control and allows the commandlet to check out files for editing.\r\n")
	TEXT("    DisableSCCSubmit\t Prevents the commandlet from submitting checked out files in revision control that have been edited.\r\n")
	TEXT("    GatherType\t Only performs a gather on the specified type of file (currently only works in a dry run). Source only runs commandlets that gather source files. Asset only runs commandlets that gather asset files. All runs commandlets that gather both source and asset files. Leaving this param out implies a gather type of All.")
	TEXT("Metadata only runs commandlets that gather metadata files. All runs commandlets that gather both source and asset files. Leaving this param out implies a gather type of All.\r\n")
	TEXT("    WorkspaceRevision\t The revision control revision that the whole workspace is synced to (eg, a Perforce changelist number). Only pass it when it's known for sure. The steps that record a gather revision next to their manifest record this one; leaving this param out makes them clear the one they recorded, as their manifest no longer matches it.\r\n")
	TEXT("    IncrementalGather\t Gathers again only the files that changed since each target's gather revision, and keeps the rest of its manifest. A target is gathered in full when that isn't possible (eg, its gather revision or the workspace revision is unknown). Needs -WorkspaceRevision and revision control.\r\n")
	);


int32 UGatherTextCommandlet::Main( const FString& Params )
{
	return Execute(Params, nullptr);
}

int32 UGatherTextCommandlet::Execute(const FString& Params, const TSharedPtr<const FGatherTextCommandletEmbeddedContext>& InEmbeddedContext)
{
	EmbeddedContext = InEmbeddedContext;

	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine(*Params, Tokens, Switches, ParamVals);
	if (Switches.Contains(TEXT("help")) || Switches.Contains(TEXT("Help")))
	{
		UE_LOGF(LogGatherTextCommandlet, Display, "%ls", *UsageText);
		return 0;
	}

	// Build up the complete list of config files to process
	TArray<FString> GatherTextConfigPaths;
	if (const FString* ConfigParamPtr = ParamVals.Find(UGatherTextCommandletBase::ConfigParam))
	{
		ConfigParamPtr->ParseIntoArray(GatherTextConfigPaths, TEXT(";"));
	}

	if (const FString* ConfigListFileParamPtr = ParamVals.Find(TEXT("ConfigList")))
	{
		if (FPaths::FileExists(*ConfigListFileParamPtr))
		{
			TArray<FString> ConfigFiles;
			FFileHelper::LoadFileToStringArray(ConfigFiles, **ConfigListFileParamPtr);
			if (ConfigFiles.Num() > 0)
			{
				GatherTextConfigPaths.Append(MoveTemp(ConfigFiles));
			}
			else
			{
				UE_LOGFMT(LogGatherTextCommandlet, Warning, "There are no config file paths in specified config ,list '{configList}'. Please check to see the is correctly populated.",
					("configList", *ConfigListFileParamPtr),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
			}
		}
		else
		{
			UE_LOGFMT(LogGatherTextCommandlet, Warning, "Specified config list file '{configList}' does not exist. No additional config files from -ConfigList can be added.",
				("configList", *ConfigListFileParamPtr),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
	}

	// @TODOLocalization: Handle the case where -config and -ConfigList both specify the same files.
	// Currently that would just mean that the config files will be launched with the relevant commandlets multiple times. The results should be correct, but it's wasted work.
	
	// Turn all relative paths into absolute paths 
	const FString& ProjectBasePath = UGatherTextCommandletBase::GetProjectBasePath();
	for (FString& GatherTextConfigPath : GatherTextConfigPaths)
	{
		if (FPaths::IsRelative(GatherTextConfigPath))
		{
			GatherTextConfigPath = FPaths::Combine(*ProjectBasePath, *GatherTextConfigPath);
		}
		GatherTextConfigPath = FConfigCacheIni::NormalizeConfigIniPath(GatherTextConfigPath);
	}

	if (GatherTextConfigPaths.Num() == 0)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Error, "-config or -ConfigList not specified. If -ConfigList was specified, please check that the file path is valid.\n{usageText}",
			("usageText", UsageText),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	bRunningDryRun = UGatherTextCommandletBase::IsDryRun(Switches);
	if (bRunningDryRun)
	{
		// The steps are handed -DryRun only, so the deprecated name is reported once, here
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (Switches.Remove(UGatherTextCommandletBase::PreviewSwitch) > 0)
		{
			UE_LOGF(LogGatherTextCommandlet, Warning, "-Preview is deprecated; use -DryRun instead.");
			Switches.AddUnique(UGatherTextCommandletBase::DryRunSwitch);
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		UE_LOGF(LogGatherTextCommandlet, Display, "Running a dry run: steps write _dryrun files beside the real ones and read them in their place. Steps that cannot run that way are skipped.");
		// -GatherType is only valid in a dry run right now 
		if (const FString* GatherTypeParamPtr = ParamVals.Find(UGatherTextCommandletBase::GatherTypeParam))
		{
			UE_LOGF(LogGatherTextCommandlet, Display, "Running commandlet with gather type %ls. Only %ls files will be gathered.", **GatherTypeParamPtr, **GatherTypeParamPtr);
		}
		else
		{
			// if the -GatherType param is not specified, we default to gathering both source, asset and metadata
			UE_LOGF(LogGatherTextCommandlet, Display, "-GatherType param not specified. Commandlet will gather source, assset and metadata.");
		}
	}

	// A dry run changes no real file, so there is nothing for revision control to open or submit
	const bool bEnableSourceControl = Switches.Contains(UGatherTextCommandletBase::EnableSourceControlSwitch) && !bRunningDryRun;
	const bool bDisableSubmit = Switches.Contains(UGatherTextCommandletBase::DisableSubmitSwitch) || bRunningDryRun;

	// Every step of this process writes through the redirection, and reads what earlier steps of it wrote
	const UE::Localization::FileUtil::FScopedDryRun DryRun(bRunningDryRun);

	TSharedPtr<FLocalizationSCC> CommandletSourceControlInfo;
	if (bEnableSourceControl)
	{
		CommandletSourceControlInfo = MakeShareable(new FLocalizationSCC());

		FText SCCErrorStr;
		if (!CommandletSourceControlInfo->IsReady(SCCErrorStr))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision Control error: {error}",
				("error", SCCErrorStr.ToString()),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}

	// The workspace revision being gathered is recorded next to the manifests as their gather revision (see UGenerateGatherManifestCommandlet)
	// It's only taken from the command line, given by whoever synced the workspace when they know it for sure, as it can't be reliably
	// queried from revision control: a workspace can have files synced at different revisions (eg, UAT Localize syncs the localization data
	// to head), so the newest synced revision can be newer than the gathered files
	{
		WorkspaceRevision = ParamVals.FindRef(UGatherTextCommandletBase::WorkspaceRevisionParam);
		if (!WorkspaceRevision.IsEmpty())
		{
			UE_LOGFMT(LogGatherTextCommandlet, Display, "Gathering at workspace revision {revision}.",
				("revision", *WorkspaceRevision),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
		else
		{
			ParamVals.Remove(UGatherTextCommandletBase::WorkspaceRevisionParam);
			UE_LOGFMT(LogGatherTextCommandlet, Display, "The workspace revision is unknown (no -WorkspaceRevision); the steps that record a gather revision will clear it.",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
	}

	// An incremental gather lists the files that changed since each target's gather revision, so it needs revision control (-EnableSCC, which
	// dry runs don't use)
	// Note: It only sees the changes submitted between the gather revision and the workspace revision, so the workspace must be synced to the
	// workspace revision, without local changes (eg, on a build machine): a local change has no revision to record as the gather revision
	bIncrementalGather = Switches.Contains(UGatherTextCommandletBase::IncrementalGatherSwitch);
	if (bIncrementalGather)
	{
		if (!CommandletSourceControlInfo)
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "An incremental gather (-{incrementalGatherSwitch}) needs revision control (-{enableSourceControlSwitch}), which isn't used in a dry run (-{dryRunSwitch}).",
				("incrementalGatherSwitch", UGatherTextCommandletBase::IncrementalGatherSwitch),
				("enableSourceControlSwitch", UGatherTextCommandletBase::EnableSourceControlSwitch),
				("dryRunSwitch", UGatherTextCommandletBase::DryRunSwitch),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}

		UE_LOGFMT(LogGatherTextCommandlet, Display, "Running an incremental gather.",
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	}

	double AllCommandletExecutionStartTime = FPlatformTime::Seconds();

	ON_SCOPE_EXIT
	{
		for (const FString& GatherTextConfigPath : GatherTextConfigPaths)
		{
			if (GConfig->FindConfigFile(GatherTextConfigPath))
			{
				GConfig->UnloadFile(GatherTextConfigPath);
			}
		}
	};

	// Schedule the work
	{
		if (!ScheduleGatherConfigs(GatherTextConfigPaths, CommandletSourceControlInfo, Tokens, Switches, ParamVals))
		{
			return -1;
		}

		if (Switches.Contains(TEXT("ScheduleOnly")))
		{
			// Only wanted to see how the tasks would be scheduled, but not actually run the work
			return 0;
		}
	}

	// DryRun cleanup at the start so this run reads nothing a previous DryRun of the same step left behind (files are kept at the end unless requested).
	//
	// Importante Note: The cleanup part belongs entirely to whoever schedules the steps. If the step is standalone, it needs to cleanup itself.
	// If there is a scheduler that started the step, it passes -DisableDryRunStartCleanup and not -EnableDryRunEndCleanup so the step cleans up nothing,
	// and the scheduler does it once before/after all steps instead. So this following code is for the case where the step is responsible for itself.
	if (bRunningDryRun && !Switches.Contains(UGatherTextCommandletBase::DisableDryRunStartCleanupSwitch))
	{
		// One left behind would be read in place of its real file, so the run would not show what a real one does
		if (!DeleteDryRunFiles())
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error,
				"Dry run: could not delete the _dryrun files a previous run left (see the warnings above), which this run would read in place of the real files.",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return -1;
		}
	}

	// Only when this commandlet is the one scheduling itself can it need cleanup on exit (see the start cleanup note above)
	// A scheduler that runs it is responsible for the cleans up at its own end and the following code should not execute.
	ON_SCOPE_EXIT
	{
		if (bRunningDryRun && Switches.Contains(UGatherTextCommandletBase::EnableDryRunEndCleanupSwitch))
		{
			DeleteDryRunFiles();
		}
	};

	// Execute the work
	{
		ON_SCOPE_EXIT
		{
			FGatherTextFromAssetsWorkerDirector::Get().StopWorkers();

			UGatherTextFromSourceCommandlet::LogStats();
		};

		if (!ExecuteGatherTextPhases(CommandletSourceControlInfo))
		{
			if (CommandletSourceControlInfo.IsValid() && !bDisableSubmit)
			{
				FText SCCErrorStr;
				if (!CommandletSourceControlInfo->CleanUp(SCCErrorStr))
				{
					UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision Control error: {error}",
						("error", SCCErrorStr.ToString()),
						("id", GatherTextCommandlet::LocalizationLogIdentifier)
					);
				}
			}
			return -1;
		}
	}

	// Deletes real per-platform files (a dry run must not)
	if (!bRunningDryRun)
	{
		CleanupStalePlatformData();
	}

	if (CommandletSourceControlInfo.IsValid() && !bDisableSubmit)
	{
		FText SCCErrorStr;
		if (CommandletSourceControlInfo->CheckinFiles(GetChangelistDescription(GatherTextConfigPaths), SCCErrorStr))
		{
			UE_LOGF(LogGatherTextCommandlet, Log, "Submitted Localization files.");
		}
		else
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision control error: {error}",
				("error", SCCErrorStr.ToString()),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			if (!CommandletSourceControlInfo->CleanUp(SCCErrorStr))
			{
				UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision control error post-cleanup: {error}",
					("error", SCCErrorStr.ToString()),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
			}
			return -1;
		}
	}
	UE_LOGF(LogGatherTextCommandlet, Display, "Completed all steps in %.2f seconds", FPlatformTime::Seconds() - AllCommandletExecutionStartTime);

	// Note: Other things use the below log as a tracker for GatherText completing successfully - DO NOT remove or edit this line without also updating those places
	UE_LOGF(LogGatherTextCommandlet, Display, "GatherText completed with exit code 0");
	return 0;
}

bool UGatherTextCommandlet::ScheduleGatherConfigs(const TArray<FString>& GatherTextConfigPaths, const TSharedPtr<FLocalizationSCC>& CommandletSourceControlInfo, const TArray<FString>& Tokens, const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals)
{
	FScopedSlowTask SlowTask(GatherTextConfigPaths.Num(), (EmbeddedContext && EmbeddedContext->SlowTaskMessageOverride) ? *EmbeddedContext->SlowTaskMessageOverride : NSLOCTEXT("GatherTextCommandlet", "GatherTextTask.SchedulingTasks", "Scheduling Localization Tasks for Targets..."));

	// Schedule the set of localization tasks we will run, as that needs to happen on the game-thread
	for (const FString& GatherTextConfigPath : GatherTextConfigPaths)
	{
		SlowTask.EnterProgressFrame();

		if (SlowTask.ShouldCancel() || (EmbeddedContext && EmbeddedContext->ShouldAbort()))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "GatherText aborted!",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		if (!GConfig->Find(GatherTextConfigPath))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Loading Config File '{configFile}' failed.",
				("configFile", GatherTextConfigPath),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		if (!ScheduleGatherConfig(GatherTextConfigPath, CommandletSourceControlInfo, Tokens, Switches, ParamVals))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "Scheduling tasks from '{configFile}' failed.",
				("configFile", GatherTextConfigPath),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}
	}

	// If any phases only have a single parallel task, then just add that to the end of the sequential tasks as the parallelization will just add overhead
	for (int32 PhaseIndex = (int32)EGatherTextCommandletPhase::FirstPhase; PhaseIndex < (int32)EGatherTextCommandletPhase::NumPhases; ++PhaseIndex)
	{
		if (FGatherTextCommandletPhase& Phase = GatherTextPhases[PhaseIndex];
			Phase.ParallelTasks.Num() == 1)
		{
			UE_LOGF(LogGatherTextCommandlet, Display, "Phase '%ls' has a single parallel task. Adding it to the end of its sequential tasks.", LexToString((EGatherTextCommandletPhase)PhaseIndex));
			Phase.SequentialTasks.Add(MoveTemp(Phase.ParallelTasks[0]));
			Phase.ParallelTasks.Reset();
		}
	}

	// Log the full set of work that we scheduled for each phase
	for (int32 PhaseIndex = (int32)EGatherTextCommandletPhase::FirstPhase; PhaseIndex < (int32)EGatherTextCommandletPhase::NumPhases; ++PhaseIndex)
	{
		auto BuildTaskStatsReport =
			[](const TArray<FGatherTextCommandletTask>& TasksArray)
			{
				TMap<FName, int32> NumTasksByClass;
				for (const FGatherTextCommandletTask& Task : TasksArray)
				{
					++NumTasksByClass.FindOrAdd(Task.Commandlet->GetClass()->GetFName());
				}

				FString TaskStatsReport;
				{
					bool bAddComma = false;
					for (const TTuple<FName, int32>& NumTasksForClass : NumTasksByClass)
					{
						if (bAddComma)
						{
							TaskStatsReport += TEXT(", ");
						}
						TaskStatsReport.AppendInt(NumTasksForClass.Value);
						TaskStatsReport += TEXT(' ');
						NumTasksForClass.Key.AppendString(TaskStatsReport);
						bAddComma = true;
					}
				}
				return TaskStatsReport;
			};

		const FGatherTextCommandletPhase& Phase = GatherTextPhases[PhaseIndex];
		UE_LOGF(LogGatherTextCommandlet, Display, "Phase '%ls':\n\t%d sequential task(s): %ls\n\t%d parallel tasks(s): %ls",
			LexToString((EGatherTextCommandletPhase)PhaseIndex),
			Phase.SequentialTasks.Num(), *BuildTaskStatsReport(Phase.SequentialTasks),
			Phase.ParallelTasks.Num(), *BuildTaskStatsReport(Phase.ParallelTasks)
			);
	}

	return true;
}

bool UGatherTextCommandlet::ScheduleGatherConfig(const FString& GatherTextConfigPath, const TSharedPtr<FLocalizationSCC>& CommandletSourceControlInfo, const TArray<FString>& Tokens, const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals)
{
	UE_LOGF(LogGatherTextCommandlet, Display, "Scheduling GatherText tasks for '%ls'", *GatherTextConfigPath);

	// Read in the platform split mode to use
	ELocTextPlatformSplitMode PlatformSplitMode = ELocTextPlatformSplitMode::None;
	{
		FString PlatformSplitModeString;
		if (GetStringFromConfig(TEXT("CommonSettings"), TEXT("PlatformSplitMode"), PlatformSplitModeString, GatherTextConfigPath))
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
		FString ManifestName;
		GetStringFromConfig(TEXT("CommonSettings"), TEXT("ManifestName"), ManifestName, GatherTextConfigPath);
		LocalizationTargetName = FPaths::GetBaseFilename(ManifestName);
	}

	FString CopyrightNotice;
	if (!GetStringFromConfig(TEXT("CommonSettings"), TEXT("CopyrightNotice"), CopyrightNotice, GatherTextConfigPath))
	{
		CopyrightNotice = GetDefault<UGeneralProjectSettings>()->CopyrightNotice;
	}

	// Basic helper that can be used only to gather a new manifest for writing
	TSharedRef<FLocTextHelper> CommandletGatherManifestHelper = MakeShared<FLocTextHelper>(LocalizationTargetName, MakeShared<FLocFileSCCNotifies>(CommandletSourceControlInfo), PlatformSplitMode);
	CommandletGatherManifestHelper->SetCopyrightNotice(CopyrightNotice);
	CommandletGatherManifestHelper->LoadManifest(ELocTextHelperLoadFlags::Create);

	// The Sites of the manifest's text, which the steps record while adding their text, and GenerateGatherManifest saves next to the manifest
	const TSharedRef<UE::GatherText::FTextSites> TargetTextSites = MakeShared<UE::GatherText::FTextSites>();

	const FString GatherTextStepPrefix = TEXT("GatherTextStep");

	// Read the list of steps from the config file (they all have the format GatherTextStep{N})
	TArray<FString> StepNames;
	GConfig->GetSectionNames(GatherTextConfigPath, StepNames);
	StepNames.RemoveAllSwap([&GatherTextStepPrefix](const FString& InStepName)
	{
		return !InStepName.StartsWith(GatherTextStepPrefix);
	});

	// Make sure the steps are sorted in ascending order (by numerical suffix)
	StepNames.Sort([&GatherTextStepPrefix](const FString& InStepNameOne, const FString& InStepNameTwo)
	{
		const FString NumericalSuffixOneStr = InStepNameOne.RightChop(GatherTextStepPrefix.Len());
		const int32 NumericalSuffixOne = FCString::Atoi(*NumericalSuffixOneStr);

		const FString NumericalSuffixTwoStr = InStepNameTwo.RightChop(GatherTextStepPrefix.Len());
		const int32 NumericalSuffixTwo = FCString::Atoi(*NumericalSuffixTwoStr);

		return NumericalSuffixOne < NumericalSuffixTwo;
	});
	// Generate the switches and params to be passed on to child commandlets
	FString GeneratedParamsAndSwitches;
	// Add all the command params with the exception of config
	for (auto ParamIter = ParamVals.CreateConstIterator(); ParamIter; ++ParamIter)
	{
		const FString& Key = ParamIter.Key();
		const FString& Val = ParamIter.Value();
		if (Key != UGatherTextCommandletBase::ConfigParam)
		{
			GeneratedParamsAndSwitches += FString::Printf(TEXT(" -%s=%s"), *Key, *Val);
		}
	}

	// Add all the command switches
	for (auto SwitchIter = Switches.CreateConstIterator(); SwitchIter; ++SwitchIter)
	{
		const FString& Switch = *SwitchIter;
		GeneratedParamsAndSwitches += FString::Printf(TEXT(" -%s"), *Switch);
	}

	// Schedule each step defined in the config file.
	EGatherTextCommandletPhase PreviousTaskPhase = EGatherTextCommandletPhase::FirstPhase;
	bool bPreviousTaskWasParallel = false;
	FString IncompatibleStepName;
	TArray<UGatherTextCommandletBase*> IncrementalGatherCommandlets;
	int32 NumAssetGatherSteps = 0;
	for (const FString& StepName : StepNames)
	{
		FString CommandletClassName = GConfig->GetStr( *StepName, TEXT("CommandletClass"), GatherTextConfigPath ) + TEXT("Commandlet");

		UClass* CommandletClass = FindFirstObject<UClass>(*CommandletClassName, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("UGatherTextCommandlet::ProcessGatherConfig"));
		if (!CommandletClass)
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "The commandlet name {commandletName} in section {section} is invalid.",
				("commandletName", CommandletClassName),
				("section", StepName),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			continue;
		}

		TStrongObjectPtr<UGatherTextCommandletBase> Commandlet(NewObject<UGatherTextCommandletBase>(GetTransientPackage(), CommandletClass));
		check(Commandlet);
		Commandlet->SetEmbeddedContext(EmbeddedContext);
		Commandlet->Initialize( CommandletGatherManifestHelper, CommandletSourceControlInfo );
		Commandlet->SetTextSites(TargetTextSites);
		// As of now, all params and switches (with the exception of config) is passed on to child commandlets
		// Instead of parsing in child commandlets, we'll just pass the params and switches along to determine if we need to run the child commandlet 
		// In a dry run, a commandlet that has not said it can run as one is skipped, as ShouldRunInDryRun() defaults to false in the base class.
		if (bRunningDryRun && !Commandlet->ShouldRunInDryRun(Switches, ParamVals))
		{
			UE_LOGF(LogGatherTextCommandlet, Display, "Should not run %ls: %ls in a dry run. Skipping.", *StepName, *CommandletClassName);
			continue;
		}

		// Where this step writes a report of its own, a dry run writes its _dryrun version too
		if (FString StepDestinationPath; bRunningDryRun && GetPathFromConfig(*StepName, TEXT("DestinationPath"), StepDestinationPath, GatherTextConfigPath))
		{
			DryRunStepDirectories.Add(MoveTemp(StepDestinationPath));
		}

		FString GeneratedCmdLine = FString::Printf(TEXT("-Config=\"%s\" -Section=%s"), *GatherTextConfigPath, *StepName);
		GeneratedCmdLine += GeneratedParamsAndSwitches;

		const bool bParallelTask = Commandlet->CanParallelize();

		// Which phase should this commandlet run it?
		if (!Commandlet->ConfigurePhase(GeneratedCmdLine))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "The commandlet name {commandletName} in section {section} failed to configure a valid phase.",
				("commandletName", CommandletClassName),
				("section", StepName),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		EGatherTextCommandletPhase TaskPhase = Commandlet->GetPhase();
		if (TaskPhase == EGatherTextCommandletPhase::NumPhases)
		{
			TaskPhase = EGatherTextCommandletPhase::Undefined;
			UE_LOGFMT(LogGatherTextCommandlet, Error, "The commandlet name {commandletName} in section {section} returned an invalid phase. It will be set to Undefined.",
				("commandletName", CommandletClassName),
				("section", StepName),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}
		if (TaskPhase == EGatherTextCommandletPhase::Undefined)
		{
			TaskPhase = PreviousTaskPhase;
			if (bPreviousTaskWasParallel && !bParallelTask)
			{
				// If the previous task was parallel and this is sequential, then we actually want to place this in the next phase to
				// ensure it runs after the previous task (as sequential tasks run before parallel tasks within the same phase)
				if (int32 PhaseIndex = (int32)TaskPhase;
					PhaseIndex < (int32)EGatherTextCommandletPhase::NumPhases - 1)
				{
					TaskPhase = (EGatherTextCommandletPhase)(PhaseIndex + 1);
				}
			}
			UE_LOGFMT(LogGatherTextCommandlet, Warning, "The commandlet name {commandletName} in section {section} is using an Undefined phase and has been placed in the {phase} phase. You should upgrade your commandlet to use a specific phase to ensure it gets sequenced correctly!",
				("commandletName", CommandletClassName),
				("section", StepName),
				("phase", LexToString(TaskPhase)),
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
		}

		bPreviousTaskWasParallel = bParallelTask;
		PreviousTaskPhase = TaskPhase;
		check(TaskPhase < EGatherTextCommandletPhase::NumPhases);

		// An incremental gather needs every step that updates the manifest to be able to do it from only the changed files
		if (bIncrementalGather && IncompatibleStepName.IsEmpty() && TaskPhase <= EGatherTextCommandletPhase::PostUpdateManifests)
		{
			if (Commandlet->CanGatherIncrementally())
			{
				IncrementalGatherCommandlets.Add(Commandlet.Get());
				if (Commandlet->IsA<UGatherTextFromAssetsCommandlet>())
				{
					++NumAssetGatherSteps;
				}
			}
			else
			{
				IncompatibleStepName = FString::Printf(TEXT("%s (%s)"), *StepName, *CommandletClassName);
			}
		}

		FGatherTextCommandletPhase& Phase = GatherTextPhases[(int32)TaskPhase];
		TArray<FGatherTextCommandletTask>& TasksArray = bParallelTask ? Phase.ParallelTasks : Phase.SequentialTasks;

		FGatherTextCommandletTask& Task = TasksArray.AddDefaulted_GetRef();
		Task.CommandletParams = MoveTemp(GeneratedCmdLine);
		Task.Commandlet = Commandlet.Get();
	}

	if (bIncrementalGather)
	{
		// Each step still filters its files as in a full gather, and only keeps those that changed
		// Note: An incremental gather always has revision control (see Main)
		check(CommandletSourceControlInfo);
		if (const TSharedPtr<FGatherTextIncrementalGatherContext> TargetIncrementalGatherContext = DecideIncrementalGather(*CommandletSourceControlInfo, GatherTextConfigPath, LocalizationTargetName, PlatformSplitMode, IncompatibleStepName, NumAssetGatherSteps))
		{
			for (UGatherTextCommandletBase* IncrementalGatherCommandlet : IncrementalGatherCommandlets)
			{
				IncrementalGatherCommandlet->SetIncrementalGatherContext(TargetIncrementalGatherContext);
			}
		}
	}

	// Where a dry run of this config writes its _dryrun files
	if (bRunningDryRun)
	{
		for (const TCHAR* PathKey : { TEXT("SourcePath"), TEXT("DestinationPath") })
		{
			if (FString TargetPath; GetPathFromConfig(TEXT("CommonSettings"), PathKey, TargetPath, GatherTextConfigPath))
			{
				DryRunTargetDirectories.Add(MoveTemp(TargetPath));
			}
		}
	}

	// Schedule the clean-up of any stale per-platform data
	{
		FString DestinationPath;
		if (GetPathFromConfig(TEXT("CommonSettings"), TEXT("DestinationPath"), DestinationPath, GatherTextConfigPath))
		{
			FString PlatformLocalizationPath = DestinationPath / FPaths::GetPlatformLocalizationFolderName();
			FSplitPlatformConfig& SplitPlatformConfig = SplitPlatformConfigs.FindOrAdd(MoveTemp(PlatformLocalizationPath));

			if (CommandletGatherManifestHelper->ShouldSplitPlatformData())
			{
				SplitPlatformConfig.bShouldSplitPlatformData = true;
				SplitPlatformConfig.PlatformsToSplit.Append(CommandletGatherManifestHelper->GetPlatformsToSplit());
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

bool UGatherTextCommandlet::ExecuteGatherTextPhases(const TSharedPtr<FLocalizationSCC>& CommandletSourceControlInfo)
{
	FScopedSlowTask SlowTask((int32)EGatherTextCommandletPhase::NumPhases, (EmbeddedContext && EmbeddedContext->SlowTaskMessageOverride) ? *EmbeddedContext->SlowTaskMessageOverride : NSLOCTEXT("GatherTextCommandlet", "GatherTextTask.RunningTasks", "Running Localization Tasks for Targets..."));

	auto RunTaskCommandlet =
		[](const FGatherTextCommandletTask& Task)
		{
			const double CommandletExecutionStartTime = FPlatformTime::Seconds();

			const FString CommandletClassName = Task.Commandlet->GetClass()->GetName();
			UE_LOGF(LogGatherTextCommandlet, Display, "Executing %ls (params: %ls)", *CommandletClassName, *Task.CommandletParams);

			if (Task.Commandlet->Main(Task.CommandletParams) != 0)
			{
				UE_LOGFMT(LogGatherTextCommandlet, Error, "{commandletName} reported an error (params: {params}).",
					("commandletName", CommandletClassName),
					("params", Task.CommandletParams),
					("id", GatherTextCommandlet::LocalizationLogIdentifier)
				);
				return false;
			}

			UE_LOGF(LogGatherTextCommandlet, Display, "Executing %ls took %.2f seconds (params: %ls)", *CommandletClassName, FPlatformTime::Seconds() - CommandletExecutionStartTime, *Task.CommandletParams);
			return true;
		};

	const bool bCanRunParallelTasks = GatherTextCommandlet::bAllowParallelTasks && (!EmbeddedContext || EmbeddedContext->IsThreadSafe());
	UE_LOGF(LogGatherTextCommandlet, Display, "CanRunParallelTasks: %ls", bCanRunParallelTasks ? TEXT("Yes") : TEXT("No"));

	for (int32 PhaseIndex = (int32)EGatherTextCommandletPhase::FirstPhase; PhaseIndex < (int32)EGatherTextCommandletPhase::NumPhases; ++PhaseIndex)
	{
		SlowTask.EnterProgressFrame();

		if (SlowTask.ShouldCancel() || (EmbeddedContext && EmbeddedContext->ShouldAbort()))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "GatherText aborted!",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		const FGatherTextCommandletPhase& Phase = GatherTextPhases[PhaseIndex];
		if (Phase.SequentialTasks.IsEmpty() && Phase.ParallelTasks.IsEmpty())
		{
			continue;
		}

		const double PhaseExecutionStartTime = FPlatformTime::Seconds();
		UE_LOGF(LogGatherTextCommandlet, Display, "Running phase '%ls' (%d sequential tasks and %d parallel tasks).", LexToString((EGatherTextCommandletPhase)PhaseIndex), Phase.SequentialTasks.Num(), Phase.ParallelTasks.Num());

		// Run sequential tasks
		if (Phase.SequentialTasks.Num() > 0)
		{
			const double SequentialTasksExecutionStartTime = FPlatformTime::Seconds();
			UE_LOGF(LogGatherTextCommandlet, Display, "Running %d sequentials task(s) in phase '%ls'...", Phase.SequentialTasks.Num(), LexToString((EGatherTextCommandletPhase)PhaseIndex));

			int32 TaskProgress = 0;
			for (const FGatherTextCommandletTask& Task : Phase.SequentialTasks)
			{
				UE_LOGF(LogGatherTextCommandlet, Display, "Starting sequential task %d of %d in phase '%ls'...", ++TaskProgress, Phase.SequentialTasks.Num(), LexToString((EGatherTextCommandletPhase)PhaseIndex));

				if (SlowTask.ShouldCancel() || (EmbeddedContext && EmbeddedContext->ShouldAbort()))
				{
					UE_LOGFMT(LogGatherTextCommandlet, Error, "GatherText aborted!",
						("id", GatherTextCommandlet::LocalizationLogIdentifier)
					);
					return false;
				}

				if (EmbeddedContext)
				{
					EmbeddedContext->RunTick();
				}

				if (!RunTaskCommandlet(Task))
				{
					return false;
				}
			}

			UE_LOGF(LogGatherTextCommandlet, Display, "%d sequentials task(s) in phase '%ls' took %.2f seconds.", Phase.SequentialTasks.Num(), LexToString((EGatherTextCommandletPhase)PhaseIndex), FPlatformTime::Seconds() - SequentialTasksExecutionStartTime);
		}
			
		if (SlowTask.ShouldCancel() || (EmbeddedContext && EmbeddedContext->ShouldAbort()))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "GatherText aborted!",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		// Run parallel tasks
		if (Phase.ParallelTasks.Num() > 0)
		{
			const double ParallelTasksExecutionStartTime = FPlatformTime::Seconds();
			UE_LOGF(LogGatherTextCommandlet, Display, "Starting %d parallel task(s) in phase '%ls'...", Phase.ParallelTasks.Num(), LexToString((EGatherTextCommandletPhase)PhaseIndex));

			if (CommandletSourceControlInfo)
			{
				CommandletSourceControlInfo->BeginParallelTasks();
			}

			std::atomic<bool> bFailedParallelTasks = false;
			ParallelFor(TEXT("GatherTextCommandlet"), Phase.ParallelTasks.Num(), 1, [this, &Phase, &RunTaskCommandlet, &bFailedParallelTasks](int32 TaskIndex)
			{
				if (EmbeddedContext)
				{
					EmbeddedContext->RunTick();
				}

				const FGatherTextCommandletTask& Task = Phase.ParallelTasks[TaskIndex];
				if (!RunTaskCommandlet(Task))
				{
					bFailedParallelTasks = true;
				}
			},
			bCanRunParallelTasks ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);

			if (CommandletSourceControlInfo)
			{
				FText SCCErrorStr;
				if (!CommandletSourceControlInfo->EndParallelTasks(SCCErrorStr))
				{
					UE_LOGFMT(LogGatherTextCommandlet, Error, "Revision Control error: {error}",
						("error", SCCErrorStr.ToString()),
						("id", GatherTextCommandlet::LocalizationLogIdentifier)
					);
				}
			}

			if (bFailedParallelTasks)
			{
				return false;
			}

			UE_LOGF(LogGatherTextCommandlet, Display, "%d parallel task(s) in phase '%ls' took %.2f seconds.", Phase.ParallelTasks.Num(), LexToString((EGatherTextCommandletPhase)PhaseIndex), FPlatformTime::Seconds() - ParallelTasksExecutionStartTime);
		}

		if (SlowTask.ShouldCancel() || (EmbeddedContext && EmbeddedContext->ShouldAbort()))
		{
			UE_LOGFMT(LogGatherTextCommandlet, Error, "GatherText aborted!",
				("id", GatherTextCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		UE_LOGF(LogGatherTextCommandlet, Display, "Phase '%ls' took %.2f seconds (%d sequential tasks and %d parallel tasks).", LexToString((EGatherTextCommandletPhase)PhaseIndex), FPlatformTime::Seconds() - PhaseExecutionStartTime, Phase.SequentialTasks.Num(), Phase.ParallelTasks.Num());

		if ((EGatherTextCommandletPhase)PhaseIndex == EGatherTextCommandletPhase::PostUpdateManifests)
		{
			// No longer need the asset gather workers after the manifests have been updated
			FGatherTextFromAssetsWorkerDirector::Get().StopWorkers();
		}
	}

	return true;
}

TSharedPtr<FGatherTextIncrementalGatherContext> UGatherTextCommandlet::DecideIncrementalGather(const FLocalizationSCC& InSourceControlInfo, const FString& GatherTextConfigPath, const FString& LocalizationTargetName, const ELocTextPlatformSplitMode PlatformSplitMode, const FString& IncompatibleStepName, const int32 NumAssetGatherSteps)
{
	auto GatherInFull = [&LocalizationTargetName](const FString& InReason)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Display, "Incremental gather: target '{target}' will be gathered in full, as {reason}.",
			("target", *LocalizationTargetName),
			("reason", *InReason),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	};

	auto GatherInFullWithWarning = [&LocalizationTargetName](const FString& InReason)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Warning, "Incremental gather: target '{target}' will be gathered in full, as {reason}.",
			("target", *LocalizationTargetName),
			("reason", *InReason),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	};

	if (WorkspaceRevision.IsEmpty())
	{
		GatherInFull(TEXT("the workspace revision is unknown (no -WorkspaceRevision)"));
		return nullptr;
	}

	if (PlatformSplitMode != ELocTextPlatformSplitMode::None)
	{
		GatherInFull(TEXT("its platform data is split (PlatformSplitMode)"));
		return nullptr;
	}

	if (!IncompatibleStepName.IsEmpty())
	{
		GatherInFull(FString::Printf(TEXT("its step %s can't be gathered incrementally"), *IncompatibleStepName));
		return nullptr;
	}

	// The asset steps of a target report to the same context, by the outermost packages that their text is named under (eg, the world of an
	// external actor): when a step gathers a world again, the merge drops the world's previous text, including that of external packages that
	// another asset step has but didn't gather again, so a target with several asset steps is gathered in full
	if (NumAssetGatherSteps > 1)
	{
		GatherInFull(FString::Printf(TEXT("it has %d asset gather steps (GatherTextFromAssets)"), NumAssetGatherSteps));
		return nullptr;
	}

	FString DestinationPath;
	FString ManifestName;
	if (!GetPathFromConfig(TEXT("CommonSettings"), TEXT("DestinationPath"), DestinationPath, GatherTextConfigPath) || !GetStringFromConfig(TEXT("CommonSettings"), TEXT("ManifestName"), ManifestName, GatherTextConfigPath))
	{
		GatherInFull(TEXT("its config has no destination path or manifest name in the 'CommonSettings' section"));
		return nullptr;
	}

	// The previous manifest is kept for the files that didn't change, so it must exist
	const FString ManifestPath = FPaths::ConvertRelativePathToFull(DestinationPath) / ManifestName;
	if (!FPaths::FileExists(ManifestPath))
	{
		GatherInFull(FString::Printf(TEXT("there's no previous manifest '%s'"), *ManifestPath));
		return nullptr;
	}

	FString GatherRevision;
	if (FString Reason;
		!UE::Localization::LocInfo::ReadGatherRevision(UE::Localization::LocInfo::GetLocInfoPath(DestinationPath, ManifestName), GatherRevision, Reason))
	{
		GatherInFull(Reason);
		return nullptr;
	}

	// A workspace older than the gather revision would gather back older text (eg, a target gathered on a newer sync)
	const bool bNothingToGatherAgain = GatherRevision.Equals(WorkspaceRevision, ESearchCase::CaseSensitive);
	if (!bNothingToGatherAgain)
	{
		bool bIsGatherRevisionNewer = false;
		if (FText Error;
			!InSourceControlInfo.IsRevisionNewer(GatherRevision, WorkspaceRevision, bIsGatherRevisionNewer, Error))
		{
			GatherInFullWithWarning(FString::Printf(TEXT("its gather revision '%s' couldn't be compared with the workspace revision '%s' (%s)"), *GatherRevision, *WorkspaceRevision, *Error.ToString()));
			return nullptr;
		}
		if (bIsGatherRevisionNewer)
		{
			GatherInFullWithWarning(FString::Printf(TEXT("its gather revision '%s' is newer than the workspace revision '%s'"), *GatherRevision, *WorkspaceRevision));
			return nullptr;
		}
	}

	// The previous Sites (in the localization record file) tell which previous text to keep, as the manifest only names one Site per text:
	// without them, the target is gathered in full, which writes them for the next gather (eg, a target last gathered before Sites were recorded)
	const TSharedRef<UE::GatherText::FTextSites> PreviousTextSites = MakeShared<UE::GatherText::FTextSites>();
	if (FString Reason; !PreviousTextSites->Load(UE::GatherText::GetLocRecordPath(DestinationPath, ManifestName), Reason))
	{
		GatherInFull(Reason);
		return nullptr;
	}

	// The previous manifest completes the text gathered again, after the gather: check that it loads now, while the target can still be gathered
	// in full (it's checked last, as it's the costliest check: GenerateGatherManifest loads it again for the merge)
	if (FText Error; !FLocTextHelper(LocalizationTargetName, /*InLocFileNotifies*/nullptr).LoadManifest(ManifestPath, ELocTextHelperLoadFlags::Load, &Error))
	{
		GatherInFullWithWarning(FString::Printf(TEXT("its previous manifest '%s' couldn't be loaded (%s)"), *ManifestPath, *Error.ToString()));
		return nullptr;
	}

	TSharedRef<FGatherTextIncrementalGatherContext> TargetIncrementalGatherContext = MakeShared<FGatherTextIncrementalGatherContext>();
	TargetIncrementalGatherContext->GatherRevision = GatherRevision;
	TargetIncrementalGatherContext->WorkspaceRevision = WorkspaceRevision;
	TargetIncrementalGatherContext->PreviousManifestPath = ManifestPath;
	TargetIncrementalGatherContext->PreviousTextSites = PreviousTextSites;

	if (bNothingToGatherAgain)
	{
		UE_LOGFMT(LogGatherTextCommandlet, Display, "Incremental gather: target '{target}' has nothing to gather again, as it was gathered at the workspace revision '{revision}'.",
			("target", *LocalizationTargetName),
			("revision", *WorkspaceRevision),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	}
	else
	{
		UE_LOGFMT(LogGatherTextCommandlet, Display, "Incremental gather: target '{target}' is gathered from the files changed since its gather revision '{gatherRevision}'.",
			("target", *LocalizationTargetName),
			("gatherRevision", *GatherRevision),
			("id", GatherTextCommandlet::LocalizationLogIdentifier)
		);
	}
	return TargetIncrementalGatherContext;
}

void UGatherTextCommandlet::CleanupStalePlatformData()
{
	IFileManager& FileManager = IFileManager::Get();

	auto RemoveDirectory = [&FileManager](const TCHAR* InDirectory)
	{
		FileManager.IterateDirectoryRecursively(InDirectory, [&FileManager](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
		{
			if (!bIsDirectory)
			{
				if (!USourceControlHelpers::IsAvailable() || !USourceControlHelpers::MarkFileForDelete(FilenameOrDirectory))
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

bool UGatherTextCommandlet::DeleteDryRunFiles() const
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

FText UGatherTextCommandlet::GetChangelistDescription(const TArray<FString>& GatherTextConfigPaths) const
{
	FString ProjectName = FApp::GetProjectName();
	if (ProjectName.IsEmpty())
	{
		ProjectName = TEXT("Engine");
	}

	FString ChangeDescriptionString = FString::Printf(TEXT("[Localization Update] %s\n\n"), *ProjectName);

	ChangeDescriptionString += TEXT("Targets:\n");
	for (const FString& GatherTextConfigPath : GatherTextConfigPaths)
	{
		const FString TargetName = FPaths::GetBaseFilename(GatherTextConfigPath, true);
		ChangeDescriptionString += FString::Printf(TEXT("  %s\n"), *TargetName);
	}

	return FText::FromString(MoveTemp(ChangeDescriptionString));
}
